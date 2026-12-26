#include <xtl.h>
#include <stdio.h>
#include <stdarg.h>
#include "Engine/Log360.h"

namespace Log360
{
    static FILE* g_LogFile = NULL;
    static DWORD g_StartTick = 0;

    void Init(const char* path)
    {
        if (g_LogFile != NULL)
        {
            return;
        }

        g_StartTick = GetTickCount();
        if (fopen_s(&g_LogFile, path, "wt") != 0)
        {
            g_LogFile = NULL;
        }
        if (g_LogFile != NULL)
        {
            fprintf(g_LogFile, "================================================\n");
            fprintf(g_LogFile, " Stalker360_Native Log (Xbox 360 / XEDK 21256.3)\n");
            fprintf(g_LogFile, "================================================\n");
            fflush(g_LogFile);
        }
    }

    void Write(const char* fmt, ...)
    {
        if (g_LogFile == NULL)
        {
            return;
        }

        DWORD ms = GetTickCount() - g_StartTick;
        fprintf(g_LogFile, "[%6lu ms] ", (unsigned long)ms);

        va_list args;
        va_start(args, fmt);
        vfprintf(g_LogFile, fmt, args);
        va_end(args);

        fprintf(g_LogFile, "\n");
    }

    void Flush()
    {
        if (g_LogFile != NULL)
        {
            fflush(g_LogFile);
        }
    }

    void Shutdown()
    {
        if (g_LogFile != NULL)
        {
            Write("Logger shutdown.");
            fflush(g_LogFile);
            fclose(g_LogFile);
            g_LogFile = NULL;
        }
    }
}
