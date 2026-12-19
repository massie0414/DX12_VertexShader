#include "Renderer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
    constexpr UINT initialWidth = 960;
    constexpr UINT initialHeight = 640;

    struct Scene
    {
        float yaw = 0.66f;
        float pitch = -0.45f;
        DisplayMode mode = DisplayMode::Combined;
        bool paused = false;

        void onKey(WPARAM key, bool repeated)
        {
            switch (key)
            {
            case '1': mode = DisplayMode::Combined; break;
            case '2': mode = DisplayMode::Color; break;
            case '3': mode = DisplayMode::UV; break;
            case VK_SPACE:
                if (!repeated)
                    paused = !paused;
                break;
            case VK_LEFT:  yaw -= 0.08f; paused = true; break;
            case VK_RIGHT: yaw += 0.08f; paused = true; break;
            case VK_UP:    pitch += 0.08f; paused = true; break;
            case VK_DOWN:  pitch -= 0.08f; paused = true; break;
            case 'R': *this = Scene{}; break;
            }
        }

        void setTitle(HWND window) const
        {
            const wchar_t* name = mode == DisplayMode::Combined ? L"頂点色 × テクスチャ"
                                : mode == DisplayMode::Color ? L"頂点色" : L"UV";
            std::wstring title = L"DirectX 12  |  Vertex Shader  ·  ";
            title += name;
            if (paused)
                title += L"  [停止中]";
            title += L"     1–3 表示切替    Space 回転/停止    ↑↓←→ 手動回転    R リセット";
            SetWindowTextW(window, title.c_str());
        }
    };

    LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_DESTROY)
        {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    HWND createWindow(HINSTANCE instance)
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"DX12VertexShaderWindow";
        if (!RegisterClassW(&wc))
            throw std::runtime_error("RegisterClassW failed");

        RECT rect{0, 0, initialWidth, initialHeight};
        constexpr DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRect(&rect, style, FALSE);
        HWND window = CreateWindowExW(0, wc.lpszClassName, L"Vertex Shader", style,
                                     CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                     rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
        if (!window)
            throw std::runtime_error("CreateWindowExW failed");
        return window;
    }

    int run(HWND window, int show, Renderer& renderer)
    {
        Scene scene;
        scene.setTitle(window);
        ShowWindow(window, show);
        using Clock = std::chrono::steady_clock;
        auto last = Clock::now();
        for (;;)
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT)
                    return static_cast<int>(msg.wParam);
                if (msg.message == WM_KEYDOWN)
                {
                    if (msg.wParam == VK_ESCAPE)
                        DestroyWindow(window);
                    else
                    {
                        scene.onKey(msg.wParam, (msg.lParam & (1LL << 30)) != 0);
                        scene.setTitle(window);
                    }
                    continue;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            RECT area{};
            GetClientRect(window, &area);
            if (IsIconic(window) || area.right == 0 || area.bottom == 0)
            {
                WaitMessage();
                last = Clock::now();
                continue;
            }

            const auto now = Clock::now();
            const float seconds = std::chrono::duration<float>(now - last).count();
            last = now;
            if (!scene.paused)
                scene.yaw += 0.45f * std::min(seconds, 0.1f);

            renderer.resize(area.right, area.bottom);
            renderer.render(scene.yaw, scene.pitch, scene.mode);
            if (scene.paused)
            {
                WaitMessage();
                last = Clock::now();
            }
        }
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show)
{
    bool capture = false;
    bool useWarp = false;
    std::wistringstream args(commandLine);
    for (std::wstring arg; args >> arg;)
    {
        if (arg == L"--capture")
            capture = true;
        else if (arg == L"--warp")
            useWarp = true;
        else
        {
            std::fprintf(stderr, "Usage: VertexShader.exe [--warp] [--capture]\n");
            return 2;
        }
    }

    try
    {
        HWND window = createWindow(instance);
        Renderer renderer(window, initialWidth, initialHeight, useWarp);
        if (capture)
        {
            const Scene scene;
            renderer.render(scene.yaw, scene.pitch, DisplayMode::Combined, "combined.bmp");
            renderer.render(scene.yaw, scene.pitch, DisplayMode::Color, "color.bmp");
            renderer.render(scene.yaw, scene.pitch, DisplayMode::UV, "uv.bmp");
            DestroyWindow(window);
            return 0;
        }
        return run(window, show, renderer);
    }
    catch (const std::exception& error)
    {
        if (capture)
            std::fprintf(stderr, "%s\n", error.what());
        else
            MessageBoxA(nullptr, error.what(), "DirectX 12 - Vertex Shader", MB_ICONERROR);
        return 1;
    }
}
