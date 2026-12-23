#pragma once

#include "protocol.h"

namespace cli {
using Args = std::vector<std::string>;

void help();
bool splitLine(const std::string &line, Args &args);
bool makeRequest(const Args &args, const std::string &token, std::uint32_t limit,
                 tsk::Frame &request);
bool printResponse(const tsk::Frame &frame, bool silent);
bool report(tsk::Error code);
}
