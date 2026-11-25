// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026, Advanced Micro Devices, Inc. All rights reserved.

#ifndef SHARED_AMDGPU_H
#define SHARED_AMDGPU_H

#include "core/common/shim/shared_handle.h"

#include <unistd.h>

namespace shim_amdgpu {

class shared : public xrt_core::shared_handle
{
  int m_fd;

public:
  explicit shared(int fd) : m_fd(fd) {}

  ~shared() override
  {
    if (m_fd != -1)
      ::close(m_fd);
  }

  export_handle
  get_export_handle() const override
  { return m_fd; }
};

} // namespace shim_amdgpu

#endif
