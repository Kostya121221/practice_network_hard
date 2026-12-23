#pragma once

#include <cstdint>
#include <iosfwd>
#include <string>

namespace tsk {
bool parseNumber(const std::string &text, std::uint32_t limit, std::uint32_t &value);
bool parseTimeout(const std::string &text, int &ms);
bool nextToken(std::istream &file, std::string &token);
}
