// MSU-1 music packs and ROM patches: see msupack.h.
#include "app/msupack.h"
#include <algorithm>
#include <cwctype>
#include "app/sys.h"

namespace {
uint32_t crc32(const uint8_t* d, size_t n) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++) v = (v & 1) ? 0xedb88320u ^ (v >> 1) : v >> 1;
      table[i] = v;
    }
    init = true;
  }
  uint32_t c = 0xffffffffu;
  for (size_t i = 0; i < n; i++) c = table[(c ^ d[i]) & 0xff] ^ (c >> 8);
  return ~c;
}

uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

bool applyBps(const std::vector<uint8_t>& p, std::vector<uint8_t>& rom, std::string* err) {
  auto fail = [&](const char* why) {
    if (err) *err = why;
    return false;
  };
  if (p.size() < 4 + 3 + 12) return fail("the BPS patch is too short");
  const size_t end = p.size() - 12;
  if (crc32(p.data(), p.size() - 4) != get32(&p[p.size() - 4])) return fail("the BPS patch is damaged");
  if (crc32(rom.data(), rom.size()) != get32(&p[end])) return fail("the patch is for another version of the ROM");
  size_t at = 4;
  bool bad = false;
  auto num = [&]() -> uint64_t {
    uint64_t v = 0, shift = 1;
    while (true) {
      if (at >= end || shift > (1ull << 56)) {
        bad = true;
        return 0;
      }
      const uint8_t x = p[at++];
      v += (x & 0x7f) * shift;
      if (x & 0x80) break;
      shift <<= 7;
      v += shift;
    }
    return v;
  };
  const uint64_t srcSize = num(), dstSize = num(), metaSize = num();
  if (bad || srcSize != rom.size() || dstSize > (64u << 20) || metaSize > end - at) return fail("the BPS patch is damaged");
  at += (size_t)metaSize;
  std::vector<uint8_t> out((size_t)dstSize);
  size_t o = 0;
  int64_t srcRel = 0, dstRel = 0;
  while (at < end) {
    const uint64_t d = num();
    if (bad) return fail("the BPS patch is damaged");
    const uint64_t len = (d >> 2) + 1;
    if (len > out.size() - o) return fail("the BPS patch is damaged");
    switch (d & 3) {
      case 0:  // (from the source, same place)
        if (o + len > rom.size()) return fail("the BPS patch is damaged");
        std::copy_n(rom.begin() + o, (size_t)len, out.begin() + o);
        o += (size_t)len;
        break;
      case 1:  // (from the patch)
        if (len > end - at) return fail("the BPS patch is damaged");
        std::copy_n(p.begin() + at, (size_t)len, out.begin() + o);
        at += (size_t)len, o += (size_t)len;
        break;
      case 2:
      case 3: {  // (from the source / what's written so far, elsewhere)
        const uint64_t off = num();
        if (bad) return fail("the BPS patch is damaged");
        int64_t& rel = (d & 3) == 2 ? srcRel : dstRel;
        rel += (off & 1 ? -1 : 1) * (int64_t)(off >> 1);
        // (a target copy may overlap what it writes: each byte only needs to exist when read)
        const bool fromSrc = (d & 3) == 2;
        if (rel < 0 || (fromSrc ? (uint64_t)rel + len > rom.size() : (uint64_t)rel >= o))
          return fail("the BPS patch is damaged");
        for (uint64_t i = 0; i < len; i++) out[o++] = (d & 3) == 2 ? rom[(size_t)rel++] : out[(size_t)rel++];
        break;
      }
    }
  }
  if (o != out.size() || crc32(out.data(), out.size()) != get32(&p[end + 4])) return fail("the BPS patch is damaged");
  rom.swap(out);
  return true;
}

bool applyIps(const std::vector<uint8_t>& p, std::vector<uint8_t>& rom, std::string* err) {
  auto fail = [&]() {
    if (err) *err = "the IPS patch is damaged";
    return false;
  };
  size_t at = 5;
  std::vector<uint8_t> out = rom;
  while (true) {
    if (at + 3 > p.size()) return fail();
    if (p[at] == 'E' && p[at + 1] == 'O' && p[at + 2] == 'F') {
      at += 3;
      if (at + 3 <= p.size()) out.resize((size_t)(p[at] << 16 | p[at + 1] << 8 | p[at + 2]));  // (a truncation)
      break;
    }
    if (at + 5 > p.size()) return fail();
    const size_t off = (size_t)(p[at] << 16 | p[at + 1] << 8 | p[at + 2]);
    size_t len = (size_t)(p[at + 3] << 8 | p[at + 4]);
    at += 5;
    const uint8_t* src = nullptr;
    uint8_t fill = 0;
    if (len == 0) {  // (one byte, repeated)
      if (at + 3 > p.size()) return fail();
      len = (size_t)(p[at] << 8 | p[at + 1]);
      fill = p[at + 2];
      at += 3;
    } else {
      if (at + len > p.size()) return fail();
      src = &p[at];
      at += len;
    }
    if (off + len > out.size()) out.resize(off + len, 0);
    for (size_t i = 0; i < len; i++) out[off + i] = src ? src[i] : fill;
  }
  rom.swap(out);
  return true;
}

std::wstring lower(std::wstring s) {
  for (auto& c : s) c = (wchar_t)std::towlower(c);
  return s;
}

bool endsWith(const std::wstring& s, const wchar_t* tail) {
  const std::wstring t = tail;
  return s.size() >= t.size() && lower(s.substr(s.size() - t.size())) == t;
}

std::wstring findPatch(const std::wstring& dir) {
  std::vector<std::wstring> names;
  if (!listFiles(dir, names)) return L"";
  std::sort(names.begin(), names.end());
  for (const auto& n : names)
    if (endsWith(n, L".bps") || endsWith(n, L".ips")) return pathJoin(dir, n);
  return L"";
}
}  // namespace

bool applyRomPatch(const std::vector<uint8_t>& patch, std::vector<uint8_t>& rom, std::string* err) {
  if (patch.size() >= 4 && std::equal(patch.begin(), patch.begin() + 4, "BPS1")) return applyBps(patch, rom, err);
  if (patch.size() >= 5 && std::equal(patch.begin(), patch.begin() + 5, "PATCH")) return applyIps(patch, rom, err);
  if (err) *err = "not a BPS or IPS patch";
  return false;
}

std::vector<std::wstring> listMsuPacks(const std::wstring& msuDir) {
  std::vector<std::wstring> names;
  listDirs(msuDir, names);
  std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) { return lower(a) < lower(b); });
  return names;
}

bool findMsuPack(const std::wstring& msuDir, const std::wstring& name, MsuPack& out, std::string* err) {
  out = MsuPack();
  const std::wstring dir = pathJoin(msuDir, name);
  std::vector<std::wstring> names;
  if (!listFiles(dir, names)) {
    if (err) *err = "its folder is missing";
    return false;
  }
  std::sort(names.begin(), names.end());
  // (the tracks: NAME-N.pcm; NAME from the .msu file if there is one, else the most common)
  std::wstring base;
  for (const auto& n : names)
    if (endsWith(n, L".msu")) base = n.substr(0, n.size() - 4);
  std::vector<std::pair<std::wstring, int>> counts;
  for (const auto& n : names) {
    if (!endsWith(n, L".pcm")) continue;
    const size_t dash = n.find_last_of(L'-');
    if (dash == std::wstring::npos || dash + 1 >= n.size() - 4) continue;
    bool digits = true;
    for (size_t i = dash + 1; i < n.size() - 4; i++) digits = digits && std::iswdigit(n[i]);
    if (!digits) continue;
    const std::wstring b = n.substr(0, dash);
    auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& c) { return lower(c.first) == lower(b); });
    if (it == counts.end()) counts.push_back({b, 1});
    else it->second++;
  }
  int tracks = 0;
  for (const auto& c : counts) {
    const bool pick = base.empty() ? c.second > tracks : lower(c.first) == lower(base);
    if (!pick) continue;
    tracks = c.second;
    out.base = pathJoin(dir, c.first);
  }
  if (!tracks) {
    if (err) *err = "no tracks (NAME-1.pcm, NAME-2.pcm, ...) in its folder";
    return false;
  }
  out.tracks = tracks;
  out.patch = findPatch(dir);
  if (out.patch.empty()) out.patch = findPatch(msuDir);
  if (out.patch.empty()) {
    if (err) *err = "no MSU-1 patch (.bps or .ips) in its folder";
    return false;
  }
  return true;
}

int msuPackGame(const std::wstring& msuDir, const std::wstring& name) {
  MsuPack pk;
  std::vector<uint8_t> p;
  const bool found = findMsuPack(msuDir, name, pk, nullptr) && readFile(pk.patch, p, 16u << 20);
  const bool bps = found && p.size() >= 8 && std::equal(p.begin(), p.begin() + 4, "BPS1");
  if (bps) {
    // (its source ROM's size: the first number)
    uint64_t v = 0, shift = 1;
    for (size_t at = 4; at < p.size() && at < 14; at++) {
      v += (uint64_t)(p[at] & 0x7f) * shift;
      if (p[at] & 0x80) break;
      shift <<= 7;
      v += shift;
    }
    if (v == 0x80000) return 2;
    if (v >= 0x200000) return 1;
  }
  const std::wstring names = lower(name) + L" " + lower(pathName(pk.base));
  if (names.find(L"smw") != std::wstring::npos || names.find(L"world") != std::wstring::npos) return 2;
  if (names.find(L"sma") != std::wstring::npos || names.find(L"all") != std::wstring::npos) return 1;
  if (found && !bps && p.size() >= 8 && std::equal(p.begin(), p.begin() + 5, "PATCH")) {
    size_t at = 5, reach = 0;
    while (at + 5 <= p.size() && !(p[at] == 'E' && p[at + 1] == 'O' && p[at + 2] == 'F')) {
      const size_t off = (size_t)(p[at] << 16 | p[at + 1] << 8 | p[at + 2]);
      size_t len = (size_t)(p[at + 3] << 8 | p[at + 4]);
      at += 5;
      if (len == 0) {
        if (at + 3 > p.size()) break;
        len = (size_t)(p[at] << 8 | p[at + 1]);
        at += 3;
      } else {
        at += len;
      }
      reach = std::max(reach, off + len);
    }
    if (reach > 0x200000) return 1;
    if (reach && reach <= 0x100000) return 2;
  }
  return 0;
}

bool overlayRomPatch(const std::vector<uint8_t>& plain, const std::vector<uint8_t>& patched,
                     std::vector<uint8_t>& rom, std::string* err) {
  auto fail = [&](const char* why) {
    if (err) *err = why;
    return false;
  };
  constexpr size_t kBank = 0x8000;
  if (plain.size() < kBank || patched.size() < plain.size() || rom.size() < plain.size())
    return fail("the patches don't fit the ROM");
  std::vector<uint8_t> out = rom;
  // (the game's own code: the header's checksum aside, which each sets for itself)
  for (size_t i = 0; i < plain.size(); i++) {
    if (patched[i] == plain[i] || (i >= 0x7fdc && i < 0x7fe0)) continue;
    if (rom[i] != plain[i]) return fail("the two patches change the same code");
    out[i] = patched[i];
  }
  auto empty = [&](const std::vector<uint8_t>& r, size_t bank) {
    const size_t a = bank * kBank, b = std::min(r.size(), a + kBank);
    if (a >= r.size()) return true;
    if (r[a] != 0x00 && r[a] != 0xff) return false;
    for (size_t i = a; i < b; i++)
      if (r[i] != r[a]) return false;
    return true;
  };
  // (its added banks: each where it is, or the first bank free in both)
  const size_t first = (plain.size() + kBank - 1) / kBank, last = (patched.size() + kBank - 1) / kBank;
  std::vector<std::pair<size_t, size_t>> banks;  // (from, to)
  for (size_t b = first; b < last; b++) {
    if (empty(patched, b)) continue;
    size_t to = b;
    if (!empty(rom, b)) {
      to = 0;
      for (size_t c = first; c < 0x40 && !to; c++) {
        bool taken = !empty(patched, c) || !empty(rom, c);
        for (const auto& m : banks) taken = taken || m.second == c;
        if (!taken) to = c;
      }
      if (!to) return fail("no room in the ROM for both patches");
    }
    banks.push_back({b, to});
  }
  auto place = [&](size_t i) {  // (where a byte of the patched ROM went)
    if (i < plain.size()) return i;
    for (const auto& m : banks)
      if (i / kBank == m.first) return m.second * kBank + i % kBank;
    return i;
  };
  for (const auto& m : banks) {
    const size_t a = m.first * kBank, n = std::min(patched.size(), a + kBank) - a;
    if (out.size() < (m.second + 1) * kBank) out.resize((m.second + 1) * kBank, 0);
    std::copy(patched.begin() + a, patched.begin() + a + n, out.begin() + m.second * kBank);
  }
  // (a moved bank: the long jumps into it - JSL, JML - from the patch's own
  // bytes follow it. Anything else that looks like a long address in it -
  // data read from it - isn't followed: not moved then.)
  for (const auto& m : banks) {
    if (m.first == m.second) continue;
    int jumps = 0;
    for (size_t i = 0; i + 3 < patched.size(); i++) {
      if ((patched[i + 3] & 0x7f) != m.first || patched[i + 2] < 0x80) continue;
      const bool jump = patched[i] == 0x22 || patched[i] == 0x5c, data = (patched[i] & 0x0f) == 0x0f;
      if (!jump && !data) continue;
      bool own = i >= plain.size();
      for (size_t k = 0; k < 4 && !own; k++) own = patched[i + k] != plain[i + k];
      if (!own) continue;
      if (i >= plain.size() && empty(patched, i / kBank)) continue;
      if (data) return fail("the music pack's patch can't be moved out of the other's way");
      out[place(i) + 3] = (uint8_t)(m.second | (patched[i + 3] & 0x80));
      jumps++;
    }
    if (!jumps) return fail("the music pack's patch can't be moved out of the other's way");
  }
  rom.swap(out);
  return true;
}
