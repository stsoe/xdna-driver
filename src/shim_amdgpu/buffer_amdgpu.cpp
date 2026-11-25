// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#include "buffer_amdgpu.h"
#include "shared_amdgpu.h"

#include "core/common/ishim.h"

#include <drm/amdgpu_drm.h>
#include <drm/drm.h>
#include <fcntl.h>
#include <stdexcept>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace shim_amdgpu {

buffer_amdgpu::
buffer_amdgpu(int fd, size_t size, uint64_t /*flags*/)
  : m_fd(fd)
  , m_size(size)
{
  union drm_amdgpu_gem_create args = {};
  args.in.bo_size      = size;
  args.in.alignment    = 4096;
  // GTT: system RAM mapped into the GPU address space, coherent on iGPU.
  args.in.domains      = AMDGPU_GEM_DOMAIN_GTT;
  args.in.domain_flags = AMDGPU_GEM_CREATE_CPU_ACCESS_REQUIRED;

  if (ioctl(m_fd, DRM_IOCTL_AMDGPU_GEM_CREATE, &args) < 0)
    throw std::runtime_error("DRM_IOCTL_AMDGPU_GEM_CREATE failed");

  m_gem_handle = args.out.handle;
}

buffer_amdgpu::
~buffer_amdgpu()
{
  if (m_mapped) {
    ::munmap(m_mapped, m_size);
    m_mapped = nullptr;
  }

  drm_gem_close close_arg = {};
  close_arg.handle = m_gem_handle;
  ioctl(m_fd, DRM_IOCTL_GEM_CLOSE, &close_arg);
}

void*
buffer_amdgpu::
map(map_type)
{
  if (m_mapped)
    return m_mapped;

  union drm_amdgpu_gem_mmap mmap_arg = {};
  mmap_arg.in.handle = m_gem_handle;

  if (ioctl(m_fd, DRM_IOCTL_AMDGPU_GEM_MMAP, &mmap_arg) < 0)
    throw std::runtime_error("DRM_IOCTL_AMDGPU_GEM_MMAP failed");

  void* ptr = ::mmap(nullptr, m_size,
                     PROT_READ | PROT_WRITE, MAP_SHARED,
                     m_fd, static_cast<off_t>(mmap_arg.out.addr_ptr));
  if (ptr == MAP_FAILED)
    throw std::runtime_error("mmap amdgpu BO failed");

  m_mapped = ptr;
  return m_mapped;
}

void
buffer_amdgpu::
unmap(void* addr)
{
  if (addr != m_mapped)
    return;
  ::munmap(m_mapped, m_size);
  m_mapped = nullptr;
}

void
buffer_amdgpu::
sync(direction, size_t, size_t)
{
  // GTT is coherent between CPU and iGPU; no explicit cache flush needed.
}

void
buffer_amdgpu::
copy(const buffer_handle*, size_t, size_t, size_t)
{
  throw xrt_core::ishim::not_supported_error(__func__);
}

buffer_amdgpu::properties
buffer_amdgpu::
get_properties() const
{
  properties props;
  props.kmhdl = m_gem_handle;
  // paddr stays at max until GPU VA mapping is implemented.
  return props;
}

std::unique_ptr<xrt_core::shared_handle>
buffer_amdgpu::
share() const
{
  drm_prime_handle prime = {};
  prime.handle = m_gem_handle;
  prime.flags  = DRM_CLOEXEC | DRM_RDWR;
  if (ioctl(m_fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime) < 0)
    throw std::runtime_error("DRM_IOCTL_PRIME_HANDLE_TO_FD failed");
  return std::make_unique<shared>(prime.fd);
}

} // namespace shim_amdgpu
