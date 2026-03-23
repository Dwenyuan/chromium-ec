// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "filecontrol.h"

int getBinarySize(std::string filePath, size_t *pLength)
{
	const char funcName[] = "get binary size";
	std::fstream binFile;
	size_t size = 0;

	binFile.open(filePath.c_str(), std::ios::in | std::ios::binary);

	if (!binFile) {
		printf("[IAP] %s - open file fail (%s)\n", funcName,
		       filePath.c_str());
		return -1;
	}

	binFile.seekg(0, std::ios::end);

	size = binFile.tellg();

	*pLength = size;

	binFile.close();

	return 0;
}

int getBinary(std::string filePath, unsigned char *pBinary, size_t length)
{
	const char funcName[] = "get binary";
	std::fstream binFile;
	size_t size = 0;
	int result = 0;

	if (pBinary == NULL) {
		printf("[IAP] %s - binary buffer is null (%s)\n", funcName,
		       filePath.c_str());
		return -1;
	}

	binFile.open(filePath.c_str(), std::ios::in | std::ios::binary);

	if (!binFile) {
		printf("[IAP] %s - open file fail (%s)\n", funcName,
		       filePath.c_str());
		return -1;
	}

	binFile.seekg(0, std::ios::end);
	size = binFile.tellg();

	if (size != length) {
		printf("[IAP] %s - file size is not match, request: %ld, recv: %ld\n",
		       funcName, size, length);
	}

	binFile.seekg(0, std::ios::beg);
	binFile.read(reinterpret_cast<char *>(pBinary), length);
	binFile.close();

	return result;
}
