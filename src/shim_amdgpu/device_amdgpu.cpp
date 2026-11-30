// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#include "device_amdgpu.h"
#include "shim_amdgpu.h"
#include "buffer_amdgpu.h"

#include "core/common/query_requests.h"
#include "core/common/smi/smi.h"
#include "core/common/smi/smi_ryzen.h"
#include "core/pcie/linux/pcidev.h"

#include <drm/amdgpu_drm.h>
#include <drm/drm.h>
#include <map>
#include <memory>
#include <sys/ioctl.h>

namespace {

namespace query = xrt_core::query;
using key_type = query::key_type;

static std::shared_ptr<xrt_core::pci::dev>
get_pdev(const xrt_core::device* device)
{
  auto pdev = xrt_core::pci::get_dev(device->get_device_id(), device->is_userpf());
  if (!pdev)
    throw xrt_core::generic_error(EINVAL, "Invalid device handle");

  return pdev;
}

// sysfs_fcn: thin wrapper that calls pdev->sysfs_get() and surfaces errors
// as query::sysfs_error.  Specialized for std::string below.
template <typename ValueType>
struct sysfs_fcn
{
  static ValueType
  get(const std::shared_ptr<xrt_core::pci::dev>& dev, const char* subdev, const char* entry)
  {
    std::string err;
    ValueType value;
    dev->sysfs_get(subdev, entry, err, value, static_cast<ValueType>(-1));
    if (!err.empty())
      throw query::sysfs_error(err);

    return value;
  }
};

template <>
struct sysfs_fcn<std::string>
{
  static std::string
  get(const std::shared_ptr<xrt_core::pci::dev>& dev, const char* subdev, const char* entry)
  {
    std::string err;
    std::string value;
    dev->sysfs_get(subdev, entry, err, value);
    if (!err.empty())
      throw query::sysfs_error(err);

    return value;
  }
};

// Query implementation structs

struct bdf
{
  using result_type = query::pcie_bdf::result_type;

  static result_type
  get(const xrt_core::device* device, key_type)
  {
    auto pdev = get_pdev(device);
    return std::make_tuple(pdev->m_domain, pdev->m_bus, pdev->m_dev, pdev->m_func);
  }
};

struct pcie_id
{
  using result_type = query::pcie_id::result_type;

  static result_type
  get(const xrt_core::device* device, key_type)
  {
    auto pdev = get_pdev(device);
    result_type id;
    id.device_id = sysfs_fcn<uint16_t>::get(pdev, "", "device");
    id.revision_id = sysfs_fcn<uint8_t>::get(pdev, "", "revision");
    return id;
  }
};

struct pcie_device
{
  using result_type = query::pcie_device::result_type;

  static result_type
  get(const xrt_core::device* device, key_type key)
  {
    return pcie_id::get(device, key).device_id;
  }
};

struct instance
{
  using result_type = query::instance::result_type;

  static result_type
  get(const xrt_core::device* device, key_type)
  {
    return get_pdev(device)->m_instance;
  }
};

static std::string
amdgpu_family_string(uint32_t family)
{
  switch (family) {
  case AMDGPU_FAMILY_SI:
    return "Radeon (GFX6)";
  case AMDGPU_FAMILY_CI:
    return "Radeon (GFX7)";
  case AMDGPU_FAMILY_KV:
    return "Radeon (GFX7, Kaveri)";
  case AMDGPU_FAMILY_VI:
    return "Radeon (GFX8)";
  case AMDGPU_FAMILY_CZ:
    return "Radeon (GFX8, Carrizo)";
  case AMDGPU_FAMILY_AI:
    return "Radeon (GFX9)";
  case AMDGPU_FAMILY_RV:
    return "Radeon (GFX9, Raven)";
  case AMDGPU_FAMILY_NV:
    return "Radeon (GFX10, RDNA2)";
  case AMDGPU_FAMILY_VGH:
    return "Radeon (GFX10, Van Gogh)";
  case AMDGPU_FAMILY_GC_11_0_0:
  case AMDGPU_FAMILY_GC_11_0_1:
    return "Radeon (GFX11, RDNA3)";
  case AMDGPU_FAMILY_GC_11_5_0:
    return "Radeon (GFX11.5, RDNA3.5)";
  default:
    return "Radeon Graphics";
  }
}

struct rom_vbnv
{
  using result_type = query::rom_vbnv::result_type;

  static result_type
  get(const xrt_core::device* device, key_type)
  {
    // Reuse the fd that the shim keeps open for the device lifetime.
    auto s = reinterpret_cast<shim_amdgpu::shim*>(device->get_device_handle());
    int fd = s->fd();

    drm_amdgpu_info_device dev_info = {};
    drm_amdgpu_info req = {};
    req.return_pointer = reinterpret_cast<uint64_t>(&dev_info);
    req.return_size = sizeof(dev_info);
    req.query = AMDGPU_INFO_DEV_INFO;

    if (ioctl(fd, DRM_IOCTL_AMDGPU_INFO, &req) < 0)
      return "Radeon Graphics";

    return amdgpu_family_string(dev_info.family);
  }
};

struct default_value
{
  static std::any
  get(const xrt_core::device*, key_type key)
  {
    switch (key) {
    case key_type::device_class:
      return query::device_class::type::ryzen;
    case key_type::is_ready:
      return query::is_ready::result_type(true);
    default:
      throw query::no_such_key(key);
    }
  }
};

// amdgpu is always a PCI device; no device-tree part string exists.
// Return empty so callers fall back to the numeric pcie_device id.
struct device_id_str
{
  using result_type = query::device_id_str::result_type;

  static result_type
  get(const xrt_core::device*, key_type)
  {
    return {};
  }
};

// sysfs_get: query::request subclass that reads a named sysfs attribute.
template <typename QueryRequestType>
struct sysfs_get : virtual QueryRequestType
{
  const char* subdev;
  const char* entry;

  sysfs_get(const char* s, const char* e)
    : subdev(s)
    , entry(e)
  {}

  std::any
  get(const xrt_core::device* device) const
  {
    return sysfs_fcn<typename QueryRequestType::result_type>
      ::get(get_pdev(device), subdev, entry);
  }
};

// function0_get: query::request subclass backed by a plain static getter.
template <typename QueryRequestType, typename Getter>
struct function0_get : virtual QueryRequestType
{
  using QueryRequestType::get;

  std::any
  get(const xrt_core::device* device) const
  {
    return Getter::get(device, QueryRequestType::key);
  }
};

// function4_get: extends function0_get with a parameterized get overload.
template <typename QueryRequestType, typename Getter>
struct function4_get : function0_get<QueryRequestType, Getter>
{
  using function0_get<QueryRequestType, Getter>::get;

  std::any
  get(const xrt_core::device* device, const std::any& param) const
  {
    return Getter::get(device, QueryRequestType::key, param);
  }
};

static std::map<query::key_type, std::unique_ptr<query::request>> query_tbl;

template <typename QueryRequestType>
static void
emplace_sysfs_get(const char* subdev, const char* entry)
{
  query_tbl.emplace(QueryRequestType::key,
    std::make_unique<sysfs_get<QueryRequestType>>(subdev, entry));
}

template <typename QueryRequestType, typename Getter>
static void
emplace_func0_request()
{
  query_tbl.emplace(QueryRequestType::key,
    std::make_unique<function0_get<QueryRequestType, Getter>>());
}

template <typename QueryRequestType, typename Getter>
static void
emplace_func4_request()
{
  query_tbl.emplace(QueryRequestType::key,
    std::make_unique<function4_get<QueryRequestType, Getter>>());
}

struct xrt_smi_config
{
  static std::any
  get(const xrt_core::device*, key_type key)
  { throw query::no_such_key(key, "Not implemented"); }

  static std::any
  get(const xrt_core::device* device, key_type key, const std::any& param)
  {
    if (key != key_type::xrt_smi_config)
      throw query::no_such_key(key, "Not implemented");

    const auto type = std::any_cast<query::xrt_smi_config::type>(param);
    switch (type) {
    case query::xrt_smi_config::type::options_config:
      return xrt_core::smi::ryzen::get_smi_config(device);
    default:
      throw query::no_such_key(key, "Not implemented");
    }
  }
};

struct xrt_smi_lists
{
  static std::any
  get(const xrt_core::device*, key_type key)
  { throw query::no_such_key(key, "Not implemented"); }

  static std::any
  get(const xrt_core::device* device, key_type key, const std::any& param)
  {
    if (key != key_type::xrt_smi_lists)
      throw query::no_such_key(key, "Not implemented");

    const auto type = std::any_cast<query::xrt_smi_lists::type>(param);
    switch (type) {
    case query::xrt_smi_lists::type::validate_tests:
      return xrt_core::smi::get_list("validate", "run");
    case query::xrt_smi_lists::type::examine_reports:
      return xrt_core::smi::get_list("examine", "report");
    case query::xrt_smi_lists::type::configure_option_options:
      return xrt_core::smi::get_option_options("configure");
    case query::xrt_smi_lists::type::subcommands:
      return xrt_core::smi::ryzen::get_subcommands_list(device);
    default:
      throw query::no_such_key(key, "Not implemented");
    }
  }
};

static void
initialize_query_table()
{
  emplace_sysfs_get<query::pcie_vendor>              ("", "vendor");
  emplace_sysfs_get<query::pcie_subsystem_vendor>    ("", "subsystem_vendor");
  emplace_sysfs_get<query::pcie_subsystem_id>        ("", "subsystem_device");
  emplace_func0_request<query::pcie_bdf,             bdf>();
  emplace_func0_request<query::pcie_id,              pcie_id>();
  emplace_func0_request<query::pcie_device,          pcie_device>();
  emplace_func0_request<query::instance,             instance>();
  emplace_func0_request<query::rom_vbnv,             rom_vbnv>();
  emplace_func0_request<query::device_class,         default_value>();
  emplace_func0_request<query::is_ready,             default_value>();
  emplace_func0_request<query::device_id_str,        device_id_str>();
  emplace_func4_request<query::xrt_smi_config,       xrt_smi_config>();
  emplace_func4_request<query::xrt_smi_lists,        xrt_smi_lists>();
}

struct X
{
  X() { initialize_query_table(); }
} x;

} // namespace

namespace shim_amdgpu {

device_amdgpu::
device_amdgpu(const pdev_amdgpu& pdev, handle_type shim_handle, id_type device_id)
  : noshim<xrt_core::device_pcie>{shim_handle, device_id, !pdev.m_is_mgmt}
  , m_pdev(pdev)
  , m_pcidev_handle(xrt_core::pci::get_dev(device_id, is_userpf()))
{}

device_amdgpu::
~device_amdgpu()
{}

const pdev_amdgpu&
device_amdgpu::
get_pdev() const
{
  return m_pdev;
}

void
device_amdgpu::
close_device()
{
  auto s = reinterpret_cast<shim*>(get_device_handle());
  if (s)
    delete s;
  // Deleting the shim closes the render node fd and drops the last device
  // reference — do not touch any member after this point.
}

std::unique_ptr<xrt_core::buffer_handle>
device_amdgpu::
alloc_bo(size_t size, uint64_t flags)
{
  auto s = reinterpret_cast<shim*>(get_device_handle());
  return std::make_unique<buffer_amdgpu>(s->fd(), size, flags);
}

const query::request&
device_amdgpu::
lookup_query(query::key_type query_key) const
{
  auto it = query_tbl.find(query_key);
  if (it == query_tbl.end())
    throw query::no_such_key(query_key);

  return *(it->second);
}

} // namespace shim_amdgpu
