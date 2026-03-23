// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <libusb.h>

enum {
	DEVSTA_NON,
	DEVSTA_INSERT,
	DEVSTA_EXISTED,
	DEVSTA_REMOVE,
};

typedef struct _DEVINFO {
	libusb_device_handle *handle;
	unsigned char ep1_addr;
	unsigned char ep2_addr;
	unsigned char ep3_addr;
	unsigned char ep4_addr;
} DEVINFO;
