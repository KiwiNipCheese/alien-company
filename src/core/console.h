#pragma once

namespace aimp {

// ---------------------------------------------------------------------------
// A live status console, enabled with console = 1 in aimp.ini.
//
// The log file records history; this shows the present. It redraws a fixed
// panel in place several times a second -- who you are, what lobby you are in,
// which peers exist, what Steam thinks of each connection, and whether packets
// are actually moving -- so a stalled session can be diagnosed at a glance
// instead of by reading a log after the fact.
// ---------------------------------------------------------------------------
class StatusConsole
{
public:
    static StatusConsole& Get();

    void Init();
    void Update(double now);      // rate-limited internally
    void Shutdown();

    bool Active() const { return m_handle != nullptr; }

private:
    void WriteLine(int row, const char* fmt, ...);

    void*  m_handle = nullptr;    // HANDLE to the console screen buffer
    double m_next   = 0.0;
    int    m_width  = 100;
};

} // namespace aimp
