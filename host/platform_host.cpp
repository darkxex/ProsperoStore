// ps5-homebrew-ui - Host (Linux/WSL) implementation of the system services.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/ps5/system.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <unistd.h>

namespace hui::sys
{

std::int64_t monotonic_us()
{
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<std::int64_t>(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
}

void log(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    std::vfprintf(stderr, format, arguments);
    va_end(arguments);
    std::fputc('\n', stderr);
}

bool hide_splash_screen()
{
    return true;
}

int language_id()
{
    // The host has no console: STORE_CONSOLE_LANGUAGE stands in for its setting, to see the
    // store in each language.
    const char *chosen = std::getenv("STORE_CONSOLE_LANGUAGE");
    return chosen ? std::atoi(chosen) : 1;
}

bool open_browser(const char *)
{
    return false; // the host has no console browser
}

void sleep_us(std::uint32_t microseconds)
{
    usleep(microseconds);
}

void park()
{
    std::exit(1);
}

void quit()
{
    std::exit(0);
}

} // namespace hui::sys

#include "system/title_registry.hpp"
namespace store::system
{
// The PC has no home screen: nothing to prepare, and every request is refused.
int prepare_title_registry()
{
    return 0;
}
int unregister_title(const std::string &)
{
    return -1;
}
} // namespace store::system
