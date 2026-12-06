#pragma once
#include "ScannerPlatform.h"
#include <fstream>
#include <string_view>

// Tail the combined compiler log while the child runs. A line may span several polls.
namespace ReviewPlatform
{
class OutputCapture
{
public:
    OutputCapture(const fs::path& log, const OutputLine& sink) : path(log), emit(sink) {}

    void drain(bool finished)
    {
        if (!emit) return;
        if (!input.is_open()) input.open(path, std::ios::binary);
        if (!input.is_open()) return;
        input.clear();
        char buffer[8192];
        do
        {
            input.read(buffer, sizeof(buffer));
            std::string_view bytes(buffer, static_cast<size_t>(input.gcount()));
            for (auto end = bytes.find('\n'); end != bytes.npos; end = bytes.find('\n'))
            {
                partial.append(bytes.substr(0, end));
                if (!partial.empty() && partial.back() == '\r') partial.pop_back();
                emit(partial);
                partial.clear();
                bytes.remove_prefix(end + 1);
            }
            partial.append(bytes);
        } while (input);
        if (finished && !partial.empty()) emit(partial);
    }
private:
    fs::path path;
    const OutputLine& emit;
    std::ifstream input;
    std::string partial;
};
}
