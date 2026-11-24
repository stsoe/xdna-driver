// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef BUFFER_AMDGPU_H
#define BUFFER_AMDGPU_H

#include "core/common/shim/buffer_handle.h"

#include <cstddef>
#include <cstdint>

namespace shim_amdgpu {

class buffer_amdgpu : public xrt_core::buffer_handle
{
  int      m_fd;
  uint32_t m_gem_handle;
  size_t   m_size;
  void*    m_mapped = nullptr;

public:
  buffer_amdgpu(int fd, size_t size, uint64_t flags);
  ~buffer_amdgpu() override;

  void*
  map(map_type type) override;

  void
  unmap(void* addr) override;

  void
  sync(direction dir, size_t size, size_t offset) override;

  void
  copy(const buffer_handle* src, size_t size,
       size_t dst_offset, size_t src_offset) override;

  properties
  get_properties() const override;

  std::unique_ptr<xrt_core::shared_handle>
  share() const override;
};

} // namespace shim_amdgpu

#endif
