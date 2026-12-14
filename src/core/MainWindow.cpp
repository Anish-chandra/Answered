#include "pch.h"
#include "Application.h"

#include <windows.h>

// Defined in main.cpp
LRESULT CALLBACK WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

namespace answered {

MainWindow::MainWindow(HINSTANCE hInstance, Application* app)
    : m_hInstance(hInstance)
    , m_app(app)
    , m_hwnd(nullptr)
{
}

MainWindow::~MainWindow()
{
    destroy();
}

bool MainWindow::create(const std::wstring& className)
{
    // Keep the class name alive for the lifetime of the window
    m_className = className;

    // Register window class
    m_wc.cbSize = sizeof(WNDCLASSEXW);
    m_wc.style = CS_DBLCLKS;
    m_wc.lpfnWndProc = WndProc;
    m_wc.cbClsExtra = 0;
    m_wc.cbWndExtra = 0;
    m_wc.hInstance = m_hInstance;
    m_wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    m_wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    m_wc.hbrBackground = nullptr; // We'll handle painting manually
    m_wc.lpszMenuName = nullptr;
    m_wc.lpszClassName = m_className.c_str();
    m_wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);

    if (!RegisterClassExW(&m_wc)) {
        Logger::get().error("Failed to register window class");
        return false;
    }

    // Calculate window size (leave room for sidebar and other elements)
    int width = 1280;
    int height = 720;

    // Create the window
    m_hwnd = CreateWindowExW(
        0,                                                          // Extended style
        className.c_str(),                                          // Class name
        L"Answered",                                                // Window title
        WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN,        // Window style
        CW_USEDEFAULT, CW_USEDEFAULT,                              // Initial position
        width, height,                                              // Initial size
        nullptr, nullptr, m_hInstance, nullptr);                    // Parent, menu, instance, params

    if (!m_hwnd) {
        Logger::get().error("Failed to create main window");
        return false;
    }

    Logger::get().info("Main window created successfully");
    return true;
}

void MainWindow::destroy()
{
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    UnregisterClassW(m_className.c_str(), m_hInstance);
}

LRESULT CALLBACK MainWindow::windowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    // Handle via the global WndProc
    return ::WndProc(hwnd, uMsg, wParam, lParam);
}

} // namespace answered