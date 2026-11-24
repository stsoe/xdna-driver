// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef SHIM_AMDGPU_H
#define SHIM_AMDGPU_H

#include "core/common/system.h"

#include <fcntl.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace shim_amdgpu {

class shim
{
  int m_fd;
  std::shared_ptr<xrt_core::device> m_device;

  static int
  open_render_node(uint32_t instance)
  {
    auto path = std::string("/dev/dri/renderD") + std::to_string(instance);
    int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0)
      throw std::runtime_error("Failed to open " + path);
    return fd;
  }

public:
  shim(xrt_core::device::id_type id, uint32_t instance)
    : m_fd(open_render_node(instance))
    , m_device(xrt_core::get_userpf_device(this, id))
  {}

  ~shim()
  {
    if (m_fd >= 0)
      ::close(m_fd);
  }

  int
  fd() const
  { return m_fd; }
};

} // namespace shim_amdgpu

#endif
