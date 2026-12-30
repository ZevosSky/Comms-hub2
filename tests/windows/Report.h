/**
 * @file Report.h
 * @brief What the desktop test writes down: lines, pictures of the whole desktop, and a few small ones as text in its output.
 */
#pragma once

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS // For fopen.
#endif
#include <algorithm>

#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <objidl.h>
using std::max; // gdiplus.h wants them, and NOMINMAX took them away.
using std::min;
#include <gdiplus.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace desk
{

inline std::wstring wide(const std::string& text)
{
    std::wstring out(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
    return out;
}

inline std::string narrow(const std::wstring& text)
{
    std::string out(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

inline std::string print(const char* format, ...)
{
    char text[1500];
    va_list values;
    va_start(values, format);
    vsnprintf(text, sizeof text, format, values);
    va_end(values);
    return text;
}

inline long widthOf(const RECT& r) { return r.right - r.left; }
inline long heightOf(const RECT& r) { return r.bottom - r.top; }
inline std::string print(const RECT& r) { return print("%ld,%ld %ldx%ld", r.left, r.top, widthOf(r), heightOf(r)); }
inline bool same(const RECT& a, const RECT& b, long slack = 0)
{
    return std::abs(a.left - b.left) <= slack && std::abs(a.top - b.top) <= slack && std::abs(a.right - b.right) <= slack && std::abs(a.bottom - b.bottom) <= slack;
}

// ---------------------------------------------------------------- pictures

struct Picture
{
    RECT area {};
    std::vector<uint32_t> pixels; ///< 0x00RRGGBB
    std::optional<COLORREF> at(long x, long y) const
    {
        if (x < area.left || y < area.top || x >= area.right || y >= area.bottom) { return {}; }
        const uint32_t p = pixels[static_cast<size_t>(y - area.top) * static_cast<size_t>(widthOf(area)) + static_cast<size_t>(x - area.left)];
        return RGB((p >> 16) & 255, (p >> 8) & 255, p & 255);
    }
};

/** A part of the desktop. */
inline Picture photograph(const RECT& area)
{
    Picture picture;
    const int left = area.left, top = area.top, width = widthOf(area), height = heightOf(area);
    picture.area = area;
    picture.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    const HDC screen = GetDC(nullptr);
    const HDC memory = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    const HGDIOBJ before = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, width, height, screen, left, top, SRCCOPY | CAPTUREBLT);
    SelectObject(memory, before);
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    GetDIBits(memory, bitmap, 0, static_cast<UINT>(height), picture.pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return picture;
}

/** The whole desktop, all monitors. */
inline Picture photograph()
{
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return photograph(RECT { left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN) });
}

/** The picture's own pixels, borrowed. */
inline Gdiplus::Bitmap asBitmap(const Picture& picture)
{
    const long width = widthOf(picture.area);
    return { width, heightOf(picture.area), width * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(const_cast<uint32_t*>(picture.pixels.data())) };
}

inline void save(const Picture& picture, const std::wstring& path)
{
    static const CLSID Png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    Gdiplus::Bitmap image = asBitmap(picture);
    image.Save(path.c_str(), &Png, nullptr);
}

/**
 * Small pictures as text among the lines of the output, for whoever gets to see the log of a build machine and not its files.
 * In the form of tests/lab/webview2_lab.cpp: "BEGIN PICTURE", lines of base64, "END PICTURE".
 */
class Album
{
public:
    enum class Why { Chosen, Failed };

    /** What does not fit any more is left out. The failures have places of their own. */
    void add(const std::string& what, const Picture& picture, Why why)
    {
        int& places = why == Why::Failed ? m_leftForFailures : m_leftForChosen;
        if (places == 0 || m_known.contains(what)) { return; }
        std::string bytes = shrunk(picture);
        if (bytes.empty() || m_bytes + bytes.size() > MostBytes) { return; }
        --places;
        m_known.insert(what);
        m_bytes += bytes.size();
        m_pictures.push_back({ (why == Why::Failed ? "FAILED " : "") + what, std::move(bytes) });
    }
    void write(FILE* to) const
    {
        constexpr size_t LineLength = 1000;
        for (size_t i = 0; i < m_pictures.size(); ++i)
        {
            const auto& [what, bytes] = m_pictures[i];
            fprintf(to, "BEGIN PICTURE %zu (JPEG, base64, %zu bytes) %s\n", i + 1, bytes.size(), what.c_str());
            const std::string text = base64(bytes);
            for (size_t at = 0; at < text.size(); at += LineLength) { fprintf(to, "%s\n", text.substr(at, LineLength).c_str()); }
            fprintf(to, "END PICTURE %zu\n", i + 1);
        }
        fflush(to);
    }

private:
    static constexpr int Width = 960;
    static constexpr size_t MostBytesEach = 45 * 1024;
    static constexpr size_t MostBytes = 1000 * 1024;

    /** Empty when it cannot be made small enough. */
    static std::string shrunk(const Picture& picture)
    {
        static const CLSID Jpeg = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
        static const GUID Quality = { 0x1d5be4b5, 0xfa4a, 0x452d, { 0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb } };
        const long from = std::max(1L, widthOf(picture.area)), width = std::min<long>(Width, from);
        const long height = std::max(1L, heightOf(picture.area) * width / from);
        Gdiplus::Bitmap whole = asBitmap(picture), less(width, height, PixelFormat24bppRGB);
        {
            Gdiplus::Graphics painter(&less);
            painter.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            painter.DrawImage(&whole, Gdiplus::Rect(0, 0, width, height), 0, 0, from, heightOf(picture.area), Gdiplus::UnitPixel);
        }
        for (ULONG quality = 65; quality >= 20; quality -= 15)
        {
            Gdiplus::EncoderParameters how {};
            how.Count = 1;
            how.Parameter[0].Guid = Quality;
            how.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
            how.Parameter[0].NumberOfValues = 1;
            how.Parameter[0].Value = &quality;
            IStream* stream = nullptr;
            if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) { return {}; }
            std::string bytes;
            STATSTG about {};
            if (less.Save(stream, &Jpeg, &how) == Gdiplus::Ok && SUCCEEDED(stream->Stat(&about, STATFLAG_NONAME)))
            {
                bytes.resize(static_cast<size_t>(about.cbSize.QuadPart));
                ULONG got = 0;
                stream->Seek({}, STREAM_SEEK_SET, nullptr);
                stream->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &got);
                bytes.resize(got);
            }
            stream->Release();
            if (!bytes.empty() && bytes.size() <= MostBytesEach) { return bytes; }
        }
        return {};
    }

    static std::string base64(const std::string& bytes)
    {
        static constexpr char Letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string text;
        for (size_t at = 0; at < bytes.size(); at += 3)
        {
            const size_t have = std::min<size_t>(3, bytes.size() - at);
            uint32_t three = 0;
            for (size_t i = 0; i < 3; ++i) { three = (three << 8) | (i < have ? static_cast<unsigned char>(bytes[at + i]) : 0U); }
            for (size_t i = 0; i < 4; ++i) { text += i <= have ? Letters[(three >> (18 - 6 * i)) & 63] : '='; }
        }
        return text;
    }

    struct Small { std::string what, bytes; };
    std::vector<Small> m_pictures;
    std::set<std::string> m_known;
    size_t m_bytes = 0;
    int m_leftForChosen = 20, m_leftForFailures = 14;
};

// ---------------------------------------------------------------- lines

class Report
{
public:
    /** `picturesInLog`: small ones as text at the end of the output. */
    Report(std::wstring folder, bool picturesInLog) : m_folder(std::move(folder)), m_picturesInLog(picturesInLog)
    {
        m_file = _wfopen((m_folder + L"\\report.txt").c_str(), L"wb");
        m_counts = _wfopen((m_folder + L"\\counts.csv").c_str(), L"wb");
        if (m_counts) { fputs("step,gdi,user,handles,private_kb,processes,all_private_kb\n", m_counts); }
    }
    void pass(const std::string& what) { line("PASS", what); ++m_passed; }
    void fail(const std::string& what)
    {
        line("FAIL", what);
        ++m_failed;
        const std::lock_guard lock(m_mutex);
        m_failures.push_back(what);
    }
    void skip(const std::string& what) { line("SKIP", what); ++m_skipped; }
    void note(const std::string& what) { line("NOTE", what); }
    /** Something came, but late. On a build machine that says more about the machine than about the program. */
    void slow(const std::string& what, ULONGLONG ms) { line("SLOW", what + print(": after %.1f s", static_cast<double>(ms) / 1000.0)); }
    /** What settles a question that nobody can answer without a real Windows. */
    void decides(const std::string& what) { line("SAYS", what); }
    bool check(bool good, const std::string& what, const std::string& detail = {})
    {
        if (good) { pass(what); } else { fail(detail.empty() ? what : what + ": " + detail); }
        return good;
    }
    void counts(const std::string& row) { if (m_counts) { fputs((row + "\n").c_str(), m_counts); fflush(m_counts); } }

    void show(const std::string& what, const Picture& picture, Album::Why why)
    {
        const std::lock_guard lock(m_mutex);
        if (m_picturesInLog) { m_album.add(what, picture, why); }
    }

    int end()
    {
        std::vector<std::string> failures;
        {
            const std::lock_guard lock(m_mutex);
            if (m_picturesInLog) { m_album.write(stdout); }
            failures = m_failures;
        }
        if (!failures.empty()) { line("----", "what failed:"); }
        for (const std::string& one : failures) { line("----", "  " + one.substr(0, 400)); }
        line("----", print("%d passed, %d failed, %d skipped", m_passed.load(), m_failed.load(), m_skipped.load()));
        return m_failed ? 1 : 0;
    }
    const std::wstring& folder() const { return m_folder; }
    int failed() const { return m_failed; }

private:
    void line(const char* kind, const std::string& what)
    {
        const std::lock_guard lock(m_mutex);
        const std::string text = print("%6.1f  %s  ", static_cast<double>(GetTickCount64() - m_start) / 1000.0, kind) + what + "\n";
        fputs(text.c_str(), stdout);
        fflush(stdout);
        if (m_file) { fputs(text.c_str(), m_file); fflush(m_file); }
    }

    std::wstring m_folder;
    std::mutex m_mutex;
    Album m_album;
    std::vector<std::string> m_failures;
    bool m_picturesInLog = false;
    FILE* m_file = nullptr;
    FILE* m_counts = nullptr;
    ULONGLONG m_start = GetTickCount64();
    std::atomic<int> m_passed = 0, m_failed = 0, m_skipped = 0;
};

} // namespace desk
