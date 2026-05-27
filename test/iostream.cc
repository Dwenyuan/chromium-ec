/* Copyright 2026 The ChromiumOS Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "test_util.h"

#include <iostream>

void run_test(int, const char **)
{
	test_reset();
	std::cout << "Hello world!\n";
	test_print_result();
}
