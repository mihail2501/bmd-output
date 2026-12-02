#pragma once
#include "core.hpp"
#include <stdexcept>

namespace bmd {
class Error : public std::runtime_error {
public:
    Error(int code, const std::string& message) : std::runtime_error(message), code_(code) {}
    int code() const noexcept { return code_; }
private:
    int code_;
};
std::string query_devices();
std::string query_modes(int device,const std::string& connection);
std::string query_mode(int device,const std::string& connection,std::uint32_t mode);
int run_decklink(const Options& options);
std::string utf8(const wchar_t* text, int size = -1);
}
