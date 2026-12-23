#pragma once

#include "protocol.h"

#include <iosfwd>

struct Config {
  std::string listen = "127.0.0.1:9000";
  std::string path = "tasks.db";
  std::string tokenFile;
  std::string logLevel = "info";
  bool protectedMode = false;
  std::uint32_t maxPayload = tsk::DEFAULT_MAX_PAYLOAD;
  int clientTimeout = 30000;
  int shutdownTimeout = 5000;
  std::vector<std::string> tokens;
};

void usage(std::ostream &out);
bool parseConfig(int argc, char **argv, Config &cfg, std::string &error);
