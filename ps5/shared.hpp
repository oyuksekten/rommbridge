// What the helper and the test app both have to know.
#pragma once
#include <cstdint>

namespace rb::ps5 {

// On 127.0.0.1. Always the same ones: after a restart the console's installer asks at the old address again. Below 10000, where the
// system takes none by itself, and not one that nexHEN, its payloads or Payload Manager use (docs/ps5-install-test.md).
inline constexpr uint16_t helloPort = 9471, streamPort = 9472;

#define RB_PS5_FOLDER "/data/rommbridge-test"
inline constexpr char folder[] = RB_PS5_FOLDER;
inline constexpr char keyPath[] = RB_PS5_FOLDER "/key.txt";
inline constexpr char testAppPath[] = RB_PS5_FOLDER "/RomMBridgeTest/eboot.elf";
inline constexpr char notePath[] = RB_PS5_FOLDER "/RomMBridgeTest/starter";  // RB_STARTER_NOTE
inline constexpr char logPath[] = RB_PS5_FOLDER "/log.txt";

}  // namespace rb::ps5
