// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "iap_control.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <format>
using namespace std::chrono_literals;

namespace elan {
namespace {
// ---------------------------------------------------------
// Status Codes
// ---------------------------------------------------------
enum IapStatus : uint8_t { kErrStaReady = 0x00, kErrStaSuccess = 0x01 };

// ---------------------------------------------------------
// Internal Constants
// ---------------------------------------------------------
constexpr uint8_t kGoogleFwVerPrefix = 0x10;
constexpr uint32_t kBaseRomAddress = 0x0000;

// ---------------------------------------------------------
// Endpoints & Lengths
// ---------------------------------------------------------
constexpr uint8_t kEp1Addr = 0x01;
constexpr uint8_t kEp2Addr = 0x82;
constexpr uint8_t kEp3Addr = 0x03;
constexpr uint8_t kEp4Addr = 0x84;

constexpr size_t kEp3Length = 64;
constexpr size_t kEp4Length = 64;

// ---------------------------------------------------------
// Command Codes
// ---------------------------------------------------------
constexpr uint8_t kCmdRunIap = 0x20;
constexpr uint8_t kCmdFinishedIap = 0x21;
constexpr uint8_t kCmdSoftwareReset = 0x22;
constexpr uint8_t kCmdGetFwVersion = 0x41;
constexpr uint8_t kCmdAbortProcess = 0x48;
constexpr uint8_t kCmdWriteRom = 0xA0;
constexpr uint8_t kCmdWriteRomFinish = 0xA1;
constexpr uint8_t kCmdSetRomAddress = 0xA4;
constexpr uint8_t kCmdReadRom = 0xE0;
constexpr uint8_t kCmdReadRomFinish = 0xE1;
}  // namespace

IapControl::IapControl(std::unique_ptr<UsbBackend> usb_backend)
    : usb_(std::move(usb_backend)) {}

std::expected<void, IapError> IapControl::Initialize(uint16_t vid,
                                                     uint16_t pid) {
  if (int err = usb_->Initialize(); err != 0) {
    return std::unexpected(IapError::UsbInitFailed);
  }
  if (int err = usb_->OpenDevice(vid, pid); err != 0) {
    return std::unexpected(IapError::DeviceNotFound);
  }
  return {};
}

std::expected<void, IapError> IapControl::RunIapProcess(
    std::span<const uint8_t> rom) {
  if (auto res = AbortProcess(); !res) return std::unexpected(res.error());

  auto fw_ver_info = GetFwVersion();
  if (!fw_ver_info) return std::unexpected(fw_ver_info.error());

  // the Google fw prefix is defined in bits 8-15 (not bits 24-31).
  uint8_t fw_ver_google = fw_ver_info->fw_ver >> 8;
  if (fw_ver_google != kGoogleFwVerPrefix) {
    return std::unexpected(IapError::InvalidFirmware);
  }

  auto checksum = GetChecksum(rom);
  if (!checksum) return std::unexpected(checksum.error());

  if (auto res = RunIap(0); !res) return std::unexpected(res.error());

  // write rom
  LogInfo("[IAP] {} - write rom data\n", __func__);
  if (auto res = SetRomAddress(kBaseRomAddress); !res)
    return std::unexpected(res.error());

  if (auto res = WriteRom(rom.size()); !res)
    return std::unexpected(res.error());

  if (auto res = WriteRomData(rom); !res) return std::unexpected(res.error());

  if (auto res = WriteRomFinish(*checksum); !res)
    return std::unexpected(res.error());

  // read rom
  LogInfo("[IAP] {} - verify rom data\n", __func__);
  if (auto res = SetRomAddress(kBaseRomAddress); !res)
    return std::unexpected(res.error());

  if (auto res = ReadRom(rom.size()); !res) return std::unexpected(res.error());

  std::vector<uint8_t> rom_read(rom.size());
  if (auto res = ReadRomData(rom_read); !res)
    return std::unexpected(res.error());

  auto checksum_read = GetChecksum(rom_read);
  if (!checksum_read) return std::unexpected(checksum_read.error());

  if (auto res = ReadRomFinish(*checksum_read); !res)
    return std::unexpected(res.error());

  // compare data
  if (!std::ranges::equal(rom, rom_read))
    return std::unexpected(IapError::DataMismatch);

  // finish iap
  if (auto res = FinishIap(*checksum); !res)
    return std::unexpected(res.error());

  LogInfo("[IAP] {} - iap success\n", __func__);

  if (auto res = SoftwareReset(); !res) return std::unexpected(res.error());

  LogInfo("[IAP] {} - sw reset\n", __func__);

  return {};
}

std::expected<void, IapError> IapControl::SetProgressCallback(
    std::function<void(size_t, size_t)> callback) {
  progress_callback_ = callback;

  return {};
}

std::expected<void, IapError> IapControl::RunIap(uint8_t iap_mode) {
  IapCommandPacket packet = {
      .cmd_code = kCmdRunIap, .reserved = {0}, .iap_mode = iap_mode};
  return IapCommand(packet);
}

std::expected<void, IapError> IapControl::FinishIap(uint32_t checksum) {
  return SendCmdWithU32Payload(kCmdFinishedIap, checksum);
}

std::expected<void, IapError> IapControl::SoftwareReset() {
  return SendCmdOnly(kCmdSoftwareReset);
}

std::expected<FwVerInfo, IapError> IapControl::GetFwVersion() {
  IapCommandPacket packet = {
      .cmd_code = kCmdGetFwVersion, .reserved = {0}, .payload_le = 0};
  IapStatusPacket stat_recv = {};

  if (auto res = IapSendCommand(packet.AsByteSpan()); !res) {
    return std::unexpected(res.error());
  }

  if (auto res = IapRecvStatus(stat_recv.AsByteSpan()); !res) {
    return std::unexpected(res.error());
  }

  if (stat_recv.cmd_echo != packet.cmd_code ||
      stat_recv.status_code != kErrStaSuccess) {
    return std::unexpected(IapError::CommandFailed);
  }

  uint32_t fw_ver = ToLittleEndian(stat_recv.return_value);

  LogInfo("[IAP] {} - fw version: 0x{:08X}, boot type: 0x{:02X}\n", __func__,
          fw_ver, stat_recv.boot_type);

  return FwVerInfo{.fw_ver = fw_ver, .boot_type = stat_recv.boot_type};
}

std::expected<void, IapError> IapControl::AbortProcess() {
  return SendCmdOnly(kCmdAbortProcess);
}

std::expected<void, IapError> IapControl::WriteRom(uint32_t length) {
  return SendCmdWithU32Payload(kCmdWriteRom, length);
}

std::expected<void, IapError> IapControl::WriteRomFinish(uint32_t checksum) {
  return SendCmdWithU32Payload(kCmdWriteRomFinish, checksum);
}

std::expected<void, IapError> IapControl::SetRomAddress(uint32_t address) {
  return SendCmdWithU32Payload(kCmdSetRomAddress, address);
}

std::expected<void, IapError> IapControl::ReadRom(uint32_t length) {
  return SendCmdWithU32Payload(kCmdReadRom, length);
}

std::expected<void, IapError> IapControl::ReadRomFinish(uint32_t checksum) {
  return SendCmdWithU32Payload(kCmdReadRomFinish, checksum);
}

std::expected<void, IapError> IapControl::WriteRomData(
    std::span<const uint8_t> buff) {
  if (buff.empty()) return std::unexpected(IapError::BufferEmpty);

  const size_t total_size = buff.size();
  auto remaining = buff;  // Create a mutable view of the const data

  while (!remaining.empty()) {
    size_t chunk_size = std::min(remaining.size(), kEp3Length);

    // Slice off the front chunk, then advance the remaining view
    auto chunk = remaining.first(chunk_size);
    remaining = remaining.subspan(chunk_size);

    if (auto res = IapSendData(chunk); !res) {
      LogErr("[IAP] {} - fail\n", __func__);
      return std::unexpected(res.error());
    }

    if (progress_callback_) {
      progress_callback_(total_size - remaining.size(), total_size);
    }
  }
  return {};
}

std::expected<void, IapError> IapControl::ReadRomData(std::span<uint8_t> buff) {
  if (buff.empty()) return std::unexpected(IapError::BufferEmpty);

  const size_t total_size = buff.size();
  auto remaining = buff;

  while (!remaining.empty()) {
    size_t chunk_size = std::min(remaining.size(), kEp4Length);

    auto chunk = remaining.first(chunk_size);
    remaining = remaining.subspan(chunk_size);

    if (auto res = IapRecvData(chunk); !res) {
      LogErr("[IAP] {} - fail\n", __func__);
      return std::unexpected(res.error());
    }

    if (progress_callback_) {
      progress_callback_(total_size - remaining.size(), total_size);
    }
  }
  return {};
}

std::expected<void, IapError> IapControl::SendCmdOnly(uint8_t cmd_code) {
  IapCommandPacket packet = {
      .cmd_code = cmd_code, .reserved = {0}, .payload_le = 0};
  return IapCommand(packet);
}

std::expected<void, IapError> IapControl::SendCmdWithU32Payload(
    uint8_t cmd_code, uint32_t payload_val) {
  IapCommandPacket packet = {.cmd_code = cmd_code,
                             .reserved = {0},
                             .payload_le = ToLittleEndian(payload_val)};

  return IapCommand(packet);
}

std::expected<void, IapError> IapControl::IapCommand(
    const IapCommandPacket &packet) {
  IapStatusPacket stat_recv = {};

  if (auto res = IapSendCommand(packet.AsByteSpan()); !res) {
    return std::unexpected(res.error());
  }

  if (auto res = IapRecvStatus(stat_recv.AsByteSpan()); !res) {
    return std::unexpected(res.error());
  }

  if (stat_recv.cmd_echo != packet.cmd_code ||
      stat_recv.status_code != kErrStaSuccess) {
    uint32_t debug_val = ToLittleEndian(stat_recv.return_value);
    auto debug_str = debug_val ? std::format("0x{:08X}", debug_val) : "N/A";

    LogErr(
        "[IAP] {} - fail, cmd id: 0x{:02X}, "
        "error code: 0x{:02X}, value: {}\n",
        __func__, packet.cmd_code, stat_recv.status_code, debug_str);
    return std::unexpected(IapError::CommandFailed);
  }

  return {};
}

std::expected<void, IapError> IapControl::IapSendCommand(
    std::span<const uint8_t> buff) {
  return DoUsbTransfer(kEp1Addr, buff);
}

std::expected<void, IapError> IapControl::IapRecvStatus(
    std::span<uint8_t> buff) {
  return DoUsbTransfer(kEp2Addr, buff);
}

std::expected<void, IapError> IapControl::IapSendData(
    std::span<const uint8_t> buff) {
  return DoUsbTransfer(kEp3Addr, buff);
}

std::expected<void, IapError> IapControl::IapRecvData(std::span<uint8_t> buff) {
  return DoUsbTransfer(kEp4Addr, buff);
}

std::expected<void, IapError> IapControl::DoUsbTransfer(
    uint8_t endpoint, std::span<uint8_t> buff,
    const std::source_location location) {
  if (buff.empty()) {
    return std::unexpected(IapError::BufferEmpty);
  }

  if (int err = usb_->InterruptTransfer(endpoint, buff, 1000ms); err != 0) {
    LogErr("[IAP] {} - transfer fail, code: {}\n", location.function_name(),
           err);
    return std::unexpected(IapError::TransferFailed);
  }
  return {};
}

std::expected<void, IapError> IapControl::DoUsbTransfer(
    uint8_t endpoint, std::span<const uint8_t> buff,
    const std::source_location location) {
  // Safely cast away const for OUT transfers. The libusb C API lacks the
  // const qualifier, but it does not modify
  // the host buffer during an OUT transfer.
  return DoUsbTransfer(
      endpoint,
      std::span<uint8_t>(const_cast<uint8_t *>(buff.data()), buff.size()),
      location);
}

std::expected<void, IapError> IapControl::Set32Le(std::span<uint8_t> buff,
                                                  uint32_t value) {
  if (buff.size() < sizeof(value)) {
    return std::unexpected(IapError::BufferTooSmall);
  }

  uint32_t le_value = ToLittleEndian(value);
  std::memcpy(buff.data(), &le_value, sizeof(le_value));

  return {};
}

std::expected<uint32_t, IapError> IapControl::Get32Le(
    std::span<const uint8_t> buff) {
  if (buff.size() < sizeof(uint32_t)) {
    return std::unexpected(IapError::BufferTooSmall);
  }

  uint32_t value;
  std::memcpy(&value, buff.data(), sizeof(value));

  return ToLittleEndian(value);
}

std::expected<uint32_t, IapError> IapControl::GetChecksum(
    std::span<const uint8_t> buff) {
  if ((buff.size() % 4) != 0) return std::unexpected(IapError::BufferTooSmall);

  uint32_t checksum = 0;
  auto remaining = buff;

  while (!remaining.empty()) {
    // Consume exactly 4 bytes, then advance
    if (auto val = Get32Le(remaining.first(4))) {
      checksum += *val;
    }
    remaining = remaining.subspan(4);
  }

  return checksum;
}
}  // namespace elan
