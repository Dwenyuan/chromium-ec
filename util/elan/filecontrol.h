// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdio.h>
#include <stdlib.h>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>

int getBinarySize(std::string filePath, size_t *pLength);
int getBinary(std::string filePath, unsigned char *pBinary, size_t length);
