#include "options.h"

#include <climits>
#include <istream>

namespace tsk {
bool parseNumber(const std::string &text, std::uint32_t limit, std::uint32_t &value) {
  if (text.empty())
    return false;

  std::uint64_t n = 0;
  for (char c : text) {
    if (c < '0' || c > '9')
      return false;
    n = n * 10 + (c - '0');
    if (n > limit)
      return false;
  }
  value = static_cast<std::uint32_t>(n);
  return true;
}

bool parseTimeout(const std::string &text, int &ms) {
  std::uint32_t value;
  if (!parseNumber(text, INT_MAX, value) || value == 0)
    return false;
  ms = static_cast<int>(value);
  return true;
}

bool nextToken(std::istream &file, std::string &token) {
  while (std::getline(file, token)) {
    if (!token.empty() && token.back() == '\r')
      token.pop_back();
    if (!token.empty() && token.front() != '#')
      return true;
  }
  return false;
}
}
