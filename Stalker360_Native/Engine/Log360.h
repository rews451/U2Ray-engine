#pragma once

namespace Log360
{
    void Init(const char* path);
    void Write(const char* fmt, ...);
    void Flush();
    void Shutdown();
}
