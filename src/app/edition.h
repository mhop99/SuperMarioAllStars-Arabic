// Which app this is: Super Mario All-Stars (Super Mario World beside it, from
// its own ROM, when turned on), or Super Mario World on its own (the
// SuperMarioWorld target, built with SMAS_SMW_ONLY: its card alone in the
// launcher, no All-Stars ROM looked for, its own settings file).
#pragma once

#ifdef SMAS_SMW_ONLY
constexpr bool kSmwOnly = true;
#else
constexpr bool kSmwOnly = false;
#endif

// Its name; the folder its files are kept in (Linux, macOS); its log and settings; Android's application id.
constexpr const char* kAppName = kSmwOnly ? "Super Mario World" : "Super Mario All-Stars";
constexpr const char* kDataName = kSmwOnly ? "SuperMarioWorld" : "SuperMarioAllStars";
constexpr const wchar_t* kLogFile = kSmwOnly ? L"smw_port.log" : L"smas_port.log";
constexpr const wchar_t* kIniFile = kSmwOnly ? L"smw_port.ini" : L"smas_port.ini";
constexpr const char* kAndroidId = kSmwOnly ? "com.darhkfox.marioworld" : "com.darhkfox.allstars";
