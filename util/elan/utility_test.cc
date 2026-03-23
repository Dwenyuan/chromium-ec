// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "utility.h"

#include <gtest/gtest.h>

namespace elan {
namespace {

// Test utility.h (Error string mapping)
TEST(UtilityTest, ToStringMapping) {
  EXPECT_EQ(ToString(IapError::FileOpenFailed), "Failed to open file");
  EXPECT_EQ(ToString(IapError::InvalidFirmware),
            "Firmware prefix does not match Google requirement");
}

}  // namespace
}  // namespace elan
