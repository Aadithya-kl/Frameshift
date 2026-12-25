#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "frameshift/config.hpp"
#include "frameshift/runtime.hpp"

struct Usage : std::invalid_argument { using std::invalid_argument::invalid_argument; };

frameshift::Adapter choose_adapter(const frameshift::Settings& settings);
frameshift::Target choose_target(const frameshift::Settings& settings);

std::string json_number(double value, bool known = true);          // null when unknown
std::string json_quantile(const std::vector<double>& values, double q);  // null when empty

enum class SessionKind { generate, serve, compute };
int run_session(const frameshift::Settings& settings, SessionKind kind, frameshift::Controls& controls);
