#pragma once

// RAII wrappers for Win32 resources used by the capture, resolver and window
// code. Every wrapper releases exactly once, restores selected GDI objects
// before deletion, and is move-only.
//
// These are header-only and deliberately free of ImGui so they can be
// exercised by the automated tests without a GUI.

#include <windows.h>

#include <utility>

namespace answered::win32 {

// HDC that is either released with ReleaseDC(window) or deleted with
// DeleteDC, depending on how it was acquired.
class UniqueHdc
{
public:
    UniqueHdc() = default;

    // For GetDC/GetWindowDC/GetDCEx handles.
    UniqueHdc(HDC hdc, HWND releaseWindow)
        : m_hdc(hdc), m_window(releaseWindow), m_useReleaseDc(true) {}

    // For CreateCompatibleDC/CreateDC handles.
    explicit UniqueHdc(HDC hdc)
        : m_hdc(hdc), m_window(nullptr), m_useReleaseDc(false) {}

    ~UniqueHdc() { reset(); }

    UniqueHdc(const UniqueHdc&) = delete;
    UniqueHdc& operator=(const UniqueHdc&) = delete;

    UniqueHdc(UniqueHdc&& other) noexcept { swap(other); }
    UniqueHdc& operator=(UniqueHdc&& other) noexcept
    {
        if (this != &other) {
            reset();
            swap(other);
        }
        return *this;
    }

    void reset()
    {
        if (m_hdc != nullptr) {
            if (m_useReleaseDc) {
                ::ReleaseDC(m_window, m_hdc);
            } else {
                ::DeleteDC(m_hdc);
            }
        }
        m_hdc = nullptr;
        m_window = nullptr;
        m_useReleaseDc = false;
    }

    HDC get() const { return m_hdc; }
    explicit operator bool() const { return m_hdc != nullptr; }

    HDC release()
    {
        HDC handle = m_hdc;
        m_hdc = nullptr;
        m_window = nullptr;
        m_useReleaseDc = false;
        return handle;
    }

private:
    void swap(UniqueHdc& other) noexcept
    {
        std::swap(m_hdc, other.m_hdc);
        std::swap(m_window, other.m_window);
        std::swap(m_useReleaseDc, other.m_useReleaseDc);
    }

    HDC m_hdc{nullptr};
    HWND m_window{nullptr};
    bool m_useReleaseDc{false};
};

// Owned GDI object (bitmap, pen, brush, font, region...). Deleted with
// DeleteObject exactly once.
class UniqueGdiObject
{
public:
    UniqueGdiObject() = default;
    explicit UniqueGdiObject(HGDIOBJ object) : m_object(object) {}
    ~UniqueGdiObject() { reset(); }

    UniqueGdiObject(const UniqueGdiObject&) = delete;
    UniqueGdiObject& operator=(const UniqueGdiObject&) = delete;

    UniqueGdiObject(UniqueGdiObject&& other) noexcept : m_object(other.m_object)
    {
        other.m_object = nullptr;
    }
    UniqueGdiObject& operator=(UniqueGdiObject&& other) noexcept
    {
        if (this != &other) {
            reset();
            m_object = other.m_object;
            other.m_object = nullptr;
        }
        return *this;
    }

    void reset()
    {
        if (m_object != nullptr) {
            ::DeleteObject(m_object);
        }
        m_object = nullptr;
    }

    HGDIOBJ get() const { return m_object; }
    explicit operator bool() const { return m_object != nullptr; }

private:
    HGDIOBJ m_object{nullptr};
};

// Selects an object into a DC and restores the previous object on
// destruction, so the object can be safely deleted afterwards.
class SelectObjectGuard
{
public:
    SelectObjectGuard(HDC dc, HGDIOBJ object)
        : m_dc(dc), m_previous(dc != nullptr ? ::SelectObject(dc, object) : nullptr) {}

    ~SelectObjectGuard()
    {
        if (m_dc != nullptr && m_previous != nullptr &&
            m_previous != HGDI_ERROR) {
            ::SelectObject(m_dc, m_previous);
        }
    }

    SelectObjectGuard(const SelectObjectGuard&) = delete;
    SelectObjectGuard& operator=(const SelectObjectGuard&) = delete;

    HGDIOBJ previous() const { return m_previous; }
    bool succeeded() const { return m_previous != nullptr && m_previous != HGDI_ERROR; }

private:
    HDC m_dc{nullptr};
    HGDIOBJ m_previous{nullptr};
};

// Generic kernel handle (file, event, process...).
class UniqueHandle
{
public:
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : m_handle(handle) {}
    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : m_handle(other.m_handle)
    {
        other.m_handle = nullptr;
    }
    UniqueHandle& operator=(UniqueHandle&& other) noexcept
    {
        if (this != &other) {
            reset();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    void reset()
    {
        if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE) {
            ::CloseHandle(m_handle);
        }
        m_handle = nullptr;
    }

    HANDLE get() const { return m_handle; }
    explicit operator bool() const
    {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE m_handle{nullptr};
};

} // namespace answered::win32
