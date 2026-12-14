#pragma once

#include <windows.h>

namespace answered {

class Application;

class MainWindow
{
public:
    MainWindow(HINSTANCE hInstance, Application* app);
    virtual ~MainWindow();

    bool create(const std::wstring& className);
    void destroy();
    HWND getHandle() const { return m_hwnd; }

private:
    HINSTANCE m_hInstance;
    Application* m_app;
    HWND m_hwnd;
    WNDCLASSEXW m_wc{};

    // Window procedure - forward declared globally
    friend LRESULT CALLBACK WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
};

} // namespace answered