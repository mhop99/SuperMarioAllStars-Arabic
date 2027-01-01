// MSU-1 music packs: a folder in the msu folder holding an MSU-1 patch (.bps or
// .ips, for the USA ROM without a copier header) and its tracks (NAME-N.pcm,
// and NAME.msu if it has one). The patch is applied to the ROM as it's loaded
// (the file on disk is never changed) and core/msu1.h plays the tracks.
// A patch can also sit in the msu folder itself, for packs that came without one.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// A BPS or IPS patch applied to `rom` (no copier header). False, with why, if
// it isn't one or (BPS) it's for another ROM.
bool applyRomPatch(const std::vector<uint8_t>& patch, std::vector<uint8_t>& rom, std::string* err);

// The pack folders' names (sorted).
std::vector<std::wstring> listMsuPacks(const std::wstring& msuDir);

struct MsuPack {
  std::wstring patch;  // the patch file
  std::wstring base;   // its tracks' path without "-N.pcm"
  int tracks = 0;
};
// The pack's patch and tracks; false, with why, if something's missing.
bool findMsuPack(const std::wstring& msuDir, const std::wstring& name, MsuPack& out, std::string* err);

// The game a pack is for: 1 Super Mario All-Stars, 2 Super Mario World, 0 if
// it can't be told. A BPS patch says its ROM's size; otherwise by the pack's
// names (smw, sma), then by how far an IPS patch reaches.
int msuPackGame(const std::wstring& msuDir, const std::wstring& name);

// An MSU-1 patch laid over a ROM another patch has changed too. `plain`: the
// ROM both were made for; `patched`: it with the MSU-1 patch; `rom`: it with
// the other, which gets the MSU-1 patch's changes. Its changes to the game's
// own code go in where the other left the game's; its added banks where they
// are, or - the other's data there - in a free bank, the long jumps into it
// from its own code following. False, with why, if they can't share the ROM.
bool overlayRomPatch(const std::vector<uint8_t>& plain, const std::vector<uint8_t>& patched,
                     std::vector<uint8_t>& rom, std::string* err);
