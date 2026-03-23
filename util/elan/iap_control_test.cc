// Copyright 2026 The ChromiumOS Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "iap_control.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>

#include "mock_usb_backend.h"

using ::testing::_;
using ::testing::Return;

namespace elan {
namespace {

class IapControlTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto mock_backend = std::make_unique<MockUsbBackend>();
    mock_usb_ = mock_backend.get();
    ctrl_ = std::make_unique<IapControl>(std::move(mock_backend));
  }

  MockUsbBackend* mock_usb_;
  std::unique_ptr<IapControl> ctrl_;
};

TEST_F(IapControlTest, InitializeSucceeds) {
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, OpenDevice(kBootVid, kBootPid)).WillOnce(Return(0));

  auto result = ctrl_->Initialize(kBootVid, kBootPid);
  EXPECT_TRUE(result.has_value());
}

TEST_F(IapControlTest, InitializeFailsWhenLibusbInitFails) {
  // libusb_init returns a non-zero error code
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(-99));

  auto result = ctrl_->Initialize(kBootVid, kBootPid);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), IapError::UsbInitFailed);
}

TEST_F(IapControlTest, InitializeFailsWhenDeviceNotFound) {
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(0));
  // Device list fetched, but VID/PID not found
  EXPECT_CALL(*mock_usb_, OpenDevice(kBootVid, kBootPid))
      .WillOnce(Return(LIBUSB_ERROR_NO_DEVICE));

  auto result = ctrl_->Initialize(kBootVid, kBootPid);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), IapError::DeviceNotFound);
}

TEST_F(IapControlTest, RejectsInvalidFirmwarePrefix) {
  // 1. Mock Init
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, OpenDevice(_, _)).WillOnce(Return(0));
  ASSERT_TRUE(ctrl_->Initialize(kBootVid, kBootPid).has_value());

  // 2. AbortProcess sequence (Send Cmd 0x48, Recv Status)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x01, _, _)).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x82, _, _))
      .WillOnce(testing::Invoke([](uint8_t, std::span<uint8_t> data, auto) {
        data[0] = 0x48;  // cmd_echo
        data[1] = 0x01;  // status_code (Success)
        return 0;
      }));

  // 3. GetFwVersion sequence (Send Cmd 0x41, Recv Status with BAD version)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x01, _, _)).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x82, _, _))
      .WillOnce(testing::Invoke([](uint8_t, std::span<uint8_t> data, auto) {
        data[0] = 0x41;  // cmd_echo
        data[1] = 0x01;  // status_code (Success)

        // Inject an invalid prefix (e.g., 0x99 instead of 0x10) into the
        // payload
        uint32_t bad_version = 0x99000000;
        std::memcpy(&data[4], &bad_version, sizeof(bad_version));
        return 0;
      }));

  // 4. Execute the main process with temp ROM data
  std::vector<uint8_t> temp_rom(64, 0xFF);
  auto result = ctrl_->RunIapProcess(temp_rom);

  // 5. Assert it caught the bad prefix
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), IapError::InvalidFirmware);
}

TEST_F(IapControlTest, RejectsMismatchedReadBackData) {
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, OpenDevice(_, _)).WillOnce(Return(0));
  ASSERT_TRUE(ctrl_->Initialize(kBootVid, kBootPid).has_value());

  uint8_t last_cmd = 0;

  // 1. Outgoing: Handle BOTH Commands (Ep 0x01) and Write Data (Ep 0x03)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(::testing::AnyOf(0x01, 0x03), _, _))
      .WillRepeatedly(testing::Invoke([&last_cmd](uint8_t ep, auto data, auto) {
        if (ep == 0x01 && !data.empty()) last_cmd = data[0];
        return 0;  // Success
      }));

  // 2. Incoming: Simulate a perfectly compliant device on Ep 0x82
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x82, _, _))
      .WillRepeatedly(testing::Invoke([&last_cmd](uint8_t, auto data, auto) {
        std::ranges::fill(data, 0);
        data[0] = last_cmd;  // Echo the command
        data[1] = 0x01;      // Status: Success

        // If asking for version (0x41), inject the 0x10 prefix at the correct
        // byte offset
        if (last_cmd == 0x41) data[5] = 0x10;

        return 0;
      }));

  // 3. Incoming Data: SABOTAGE the Read Rom endpoint (Ep 0x84)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x84, _, _))
      .WillRepeatedly(testing::Invoke([](uint8_t, auto data, auto) {
        std::ranges::fill(data, 0xDE);  // Fill buffer with corrupted data
        return 0;
      }));

  // 4. Execute & Assert
  auto result = ctrl_->RunIapProcess(std::vector<uint8_t>(64, 0xFF));

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), IapError::DataMismatch);
}

TEST_F(IapControlTest, RunIapProcessHappyPathCompletesSuccessfully) {
  // 1. Mock the Initialization
  EXPECT_CALL(*mock_usb_, Initialize()).WillOnce(Return(0));
  EXPECT_CALL(*mock_usb_, OpenDevice(_, _)).WillOnce(Return(0));
  ASSERT_TRUE(ctrl_->Initialize(kBootVid, kBootPid).has_value());

  // Create a temp 64-byte firmware payload
  std::vector<uint8_t> expected_rom(64, 0xAA);
  uint8_t last_cmd = 0;
  size_t bytes_read_so_far = 0;

  // 2. Outgoing: Accept all Commands (Ep 0x01) and ROM Data Writes (Ep 0x03)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(::testing::AnyOf(0x01, 0x03), _, _))
      .WillRepeatedly(testing::Invoke([&last_cmd](uint8_t ep, auto data, auto) {
        // If it's a command packet, record the command ID so we can echo it
        if (ep == 0x01 && !data.empty()) last_cmd = data[0];
        return 0;  // Return success
      }));

  // 3. Incoming Status: Simulate a perfectly compliant device on Ep 0x82
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x82, _, _))
      .WillRepeatedly(testing::Invoke([&last_cmd](uint8_t, auto data, auto) {
        std::ranges::fill(data, 0);
        data[0] = last_cmd;  // Echo the command we just received
        data[1] = 0x01;      // Status Code: Success

        // If the tool asks for the firmware version (0x41), inject the
        // mandatory Google prefix (0x10) into the payload.
        if (last_cmd == 0x41) data[5] = 0x10;

        return 0;
      }));

  // 4. Incoming Data: Feed the expected ROM back during the verify phase (Ep
  // 0x84)
  EXPECT_CALL(*mock_usb_, InterruptTransfer(0x84, _, _))
      .WillRepeatedly(testing::Invoke(
          [&expected_rom, &bytes_read_so_far](uint8_t, auto data, auto) {
            // Calculate how much data to feed back in this chunk
            size_t chunk_size =
                std::min(data.size(), expected_rom.size() - bytes_read_so_far);

            // Copy the pristine temp ROM into the device's read buffer
            std::ranges::copy_n(expected_rom.begin() + bytes_read_so_far,
                                chunk_size, data.begin());

            bytes_read_so_far += chunk_size;
            return 0;
          }));

  // 5. Execute the entire sequence
  auto result = ctrl_->RunIapProcess(expected_rom);

  // 6. Assert that it navigated all 15 steps, verified the ROM, and succeeded
  EXPECT_TRUE(result.has_value());
}

}  // namespace
}  // namespace elan
