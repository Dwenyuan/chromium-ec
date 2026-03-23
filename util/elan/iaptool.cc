// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "iaptool.h"

#define CMDLINE_FILE_PATH "-F"
#define CMDLINE_VID "-V"
#define CMDLINE_PID "-P"

#define STR_LENGTH 255

#define BOOT_PAGE_SIZE 64

#define BOOT_VID 0x04F3
#define BOOT_PID 0x0910

CMDLINE g_CmdLine;

int g_DispNext = 0;

int main(int argc, char *argv[])
{
	std::vector<unsigned char> binary;
	size_t binSize = 0;
	int devSta = 0;

	printf("[IAP] main - start\n");

	appInitial();

	ParseCommandLine(argv, argc, &g_CmdLine);

	// Connect Device
	devSta = connectDevice(BOOT_VID, BOOT_PID);

	printf("[IAP] main - device status: %d\n", devSta);

	if (devSta == DEVSTA_NON || devSta == DEVSTA_REMOVE) {
		printf("[IAP] main - device can't be found\n");
		appExit();
		return -1;
	}

	// Get File Size and Content
	if (getBinarySize(g_CmdLine.FilePath, &binSize)) {
		printf("[IAP] main - get binary file size fail\n");
		appExit();
		return -1;
	}

	printf("[IAP] main - binary file size %ld bytes\n", binSize);

	binary.resize(binSize);

	if (getBinary(g_CmdLine.FilePath, binary.data(), binary.size())) {
		printf("[IAP] main - get binary content fail\n");
		appExit();
		return -1;
	}

	// Write Rom
	if (iapWriteRomCode(binary.data(), binary.size(), NULL, 0)) {
		printf("[IAP] main - iap write rom fail\n");
		appExit();
		return -1;
	}

	printf("[IAP] main - exit\n");

	// App Exit
	appExit();

	return 0;
}

int ParseCommandLine(char **pArgv, int Argc, CMDLINE *pCmdLine)
{
	if (pArgv == NULL || Argc == 0)
		return -1;

	// Index 0 is application name
	for (int i = 1; i < Argc; i += 2) {
		if (strcmp(pArgv[i], CMDLINE_FILE_PATH) == 0) {
			pCmdLine->FilePath = pArgv[i + 1];
			printf("[IAP] Parase Command Line - File Path: %s\n",
			       pCmdLine->FilePath.c_str());
		} else if (strcmp(pArgv[i], CMDLINE_VID) == 0) {
			pCmdLine->Vid = strtol(pArgv[i + 1], NULL, 16);
			printf("[IAP] Parase Command Line - Vid: 0x%04X\n",
			       pCmdLine->Vid);
		} else if (strcmp(pArgv[i], CMDLINE_PID) == 0) {
			pCmdLine->Pid = strtol(pArgv[i + 1], NULL, 16);
			printf("[IAP] Parase Command Line - Pid: 0x%04X\n",
			       pCmdLine->Pid);
		}
	}

	return 0;
}

int sendData(unsigned char *pBuff, int length)
{
	const char funcName[] = "send data";
	int index = 0;
	int pageSize = BOOT_PAGE_SIZE;
	int result = 0;

	if (pBuff == NULL)
		return -1;

	while (1) {
		if (iapSendData(pBuff + index, pageSize)) {
			printf("[IAP] %s - fail, count: %d\n", funcName, index);
			result = -1;
			break;
		}

		index += pageSize;

		setProgressBar(index, length);

		if (index >= length)
			break;
	}

	return result;
}

int readData(unsigned char *pBuff, int length)
{
	const char funcName[] = "read data";
	int index = 0;
	int pageSize = BOOT_PAGE_SIZE;
	int result = 0;

	if (pBuff == NULL)
		return -1;

	while (1) {
		if (iapRecvData(pBuff + index, pageSize)) {
			printf("[IAP] %s - fail, count: %d\n", funcName, index);
			result = -1;
			break;
		}

		index += pageSize;

		setProgressBar(index, length);

		if (index >= length)
			break;
	}

	return result;
}

int iapWriteRomCode(unsigned char *pRom, uint32_t romLength,
		    unsigned char *pOpt, uint32_t optLength)
{
	const char funcName[] = "iap process";
	std::vector<unsigned char> romRead(romLength);
	uint32_t romAddr = 0x0000;
	uint32_t checksum = 0x0000;
	uint32_t fwVer = 0;
	uint8_t fwVer_Google = 0;
	uint8_t bootType = 0;
	uint8_t iapMode = 0;
	int result = 0;

	// abort process
	if (abortProcess()) {
		printf("[IAP] %s - abort process fail\n", funcName);
		return -1;
	}

	// get fw version
	if (getFwVersion(&fwVer, &bootType)) {
		printf("[IAP] %s - get fw version fail\n", funcName);
		return -1;
	}

	// fw ver start from 0x10 is only for Google
	fwVer_Google = fwVer >> 8;
	if (fwVer_Google != 0x10) {
		printf("[IAP] %s - boot code is not support this project\n",
		       funcName);
		return -1;
	}

	// run iap
	if (runIap(iapMode)) {
		printf("[IAP] %s - run iap fail\n", funcName);
		return -1;
	}

	// write rom
	printf("[IAP] %s - write rom data\n", funcName);
	if (setRomAddress(romAddr)) {
		printf("[IAP] %s - set (write) rom address fail\n", funcName);
		return -1;
	}

	if (writeRom(romLength)) {
		printf("[IAP] %s - write rom command fail\n", funcName);
		return -1;
	}

	if (sendData(reinterpret_cast<unsigned char *>(pRom), romLength)) {
		printf("[IAP] %s - write rom data fail\n", funcName);
		return -1;
	}

	if (getChecksum(reinterpret_cast<unsigned char *>(pRom), romLength,
			&checksum)) {
		printf("[IAP] %s - calculate (write rom) checksum fail\n",
		       funcName);
		return -1;
	}

	if (writeRomFinish(checksum)) {
		printf("[IAP] %s - write rom finish fail\n", funcName);
		return -1;
	}

	// read rom
	printf("[IAP] %s - verify rom data\n", funcName);
	if (setRomAddress(romAddr)) {
		printf("[IAP] %s - set (read) rom address fail\n", funcName);
		return -1;
	}

	if (readRom(romLength)) {
		printf("[IAP] %s - read rom command fail\n", funcName);
		return -1;
	}

	if (readData(romRead.data(), romLength)) {
		printf("[IAP] %s - read rom data fail\n", funcName);
		return -1;
	}

	if (getChecksum(romRead.data(), romRead.size(), &checksum)) {
		printf("[IAP] %s - calculate (read rom) checksum fail\n",
		       funcName);
		return -1;
	}

	if (readRomFinish(checksum)) {
		printf("[IAP] %s - read rom finish fail\n", funcName);
		return -1;
	}

	// compare data
	if (memcmp(pRom, romRead.data(), romLength)) {
		printf("[IAP] %s - verify rom data fail\n", funcName);
		return -1;
	}

	// finish iap
	if (getChecksum(pRom, romLength, &checksum)) {
		printf("[IAP] %s - calculate (write rom) checksum fail\n",
		       funcName);
		return -1;
	}

	if (finishIap(checksum)) {
		printf("[IAP] %s - finish iap fail\n", funcName);
		return -1;
	}

	printf("[IAP] %s - iap success\n", funcName);

	if (softwareReset()) {
		printf("[IAP] %s - sw reset fail\n", funcName);
		return -1;
	}

	printf("[IAP] %s - sw reset\n", funcName);

	return result;
}

int getChecksum(unsigned char *pBuff, int length, uint32_t *pChecksum)
{
	uint32_t checksum = 0;

	if (pBuff == NULL)
		return -1;

	for (int i = 0; i < length; i += 4) {
		uint32_t value = (uint32_t)pBuff[i] |
				 ((uint32_t)pBuff[i + 1] << 8) |
				 ((uint32_t)pBuff[i + 2] << 16) |
				 ((uint32_t)pBuff[i + 3] << 24);

		checksum += value;
	}

	*pChecksum = checksum;

	return 0;
}

void setProgressBar(int progress, int totalSize)
{
	int step = 1;
	int percent = 0;

	percent = (100 * (progress)) / totalSize;

	if (percent >= g_DispNext) {
		printf("\r[%s%s]", std::string(percent / 5, '#').c_str(),
		       std::string(100 / 5 - percent / 5, ' ').c_str());
		printf(" %d %% [Data %d of %d]", percent, progress, totalSize);
		fflush(stdout);

		g_DispNext += step;
	}

	if (percent >= 100) {
		g_DispNext = 0;
		printf("\n");
	}
}

void appInitial()
{
	g_CmdLine.Vid = BOOT_VID;
	g_CmdLine.Pid = BOOT_PID;

	initialIapControl();
}

void appExit()
{
	releaseIapcontrol();
}
