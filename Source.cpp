#include <windows.h>
#include <tchar.h>
#include <fstream>
#include <string>
#include <vector>

LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
TCHAR WinName[] = _T("MainFrame");

constexpr int SIZE_X = 160, SIZE_Y = 160, SIZE_Z = 80;
constexpr int Xmin = -6, Xmax = 6, Ymin = -6, Ymax = 6, Zmin = -1, Zmax = 11;
constexpr double hx = double(Xmax - Xmin) / SIZE_X;
constexpr double hy = double(Ymax - Ymin) / SIZE_Y;
constexpr double hz = double(Zmax - Zmin) / SIZE_Z;
constexpr int IMAGE_COUNT = 5, ROW_COUNT = 4;
constexpr int PREVIEW_SIZE = 140;
constexpr int STRIDE = (3 * SIZE_X + 3) & ~3;
constexpr DWORD PALETTE = 16777215;
constexpr int META_OFFSET = 1 << 23;
constexpr char OUT_DIR[] = "IMAGES_80";

double RAnd(double a, double b)
{
    return a + b - __builtin_sqrt(a * a + b * b);
}

double ROr(double a, double b)
{
    return a + b + __builtin_sqrt(a * a + b * b);
}

double Pawn(double x, double y, double z)
{
    const double r2 = x * x + y * y;
    const double r = __builtin_sqrt(r2);
    const double head = 1.0 - r2 - (z - 7.0) * (z - 7.0);
    const double collar = 2.0 - r2 - 9.0 * (z - 6.0) * (z - 6.0);

    const double paraboloid = (7.0 / 16.0) * (r - 4.0) * (r - 4.0) - z;
    const double body = RAnd(RAnd(paraboloid, 4.0 - r), (z - 7.0 / 16.0) * (7.0 - z));
    const double base = RAnd(9.0 - r2, z * (0.8 - z));

    return 4.0 * ROr(ROr(base, body), ROr(collar, head));
}

void Normal5(double x, double y, double z, double u, double n[IMAGE_COUNT])
{
    const double a = (Pawn(x + hx, y, z) - u) / hx;
    const double b = (Pawn(x, y + hy, z) - u) / hy;
    const double c = (Pawn(x, y, z + hz) - u) / hz;
    const double d = u - a * x - b * y - c * z;
    const double len = __builtin_sqrt(a * a + b * b + c * c + 1.0 + d * d);
    n[0] = -a / len;
    n[1] = -b / len;
    n[2] = -c / len;
    n[3] = 1.0 / len;
    n[4] = -d / len;
}

std::string LayerFileName(int layer, int image)
{
    return std::string(OUT_DIR) + "\\" + std::to_string(layer) +
           " (M" + std::to_string(image) + ").BMP";
}

void SetBMPPixel(std::vector<BYTE> &pixels, int x, int row, DWORD color)
{
    const int offset = (SIZE_Y - 1 - row) * STRIDE + 3 * x;
    pixels[offset] = static_cast<BYTE>(color >> 16);
    pixels[offset + 1] = static_cast<BYTE>(color >> 8);
    pixels[offset + 2] = static_cast<BYTE>(color);
}

bool SaveBMP(const std::string &filename, const std::vector<BYTE> &pixels)
{
    BITMAPFILEHEADER bf{};
    BITMAPINFOHEADER bi{};
    bf.bfType = 0x4D42;
    bf.bfOffBits = sizeof(bf) + sizeof(bi);
    bf.bfSize = bf.bfOffBits + static_cast<DWORD>(pixels.size());
    bi.biSize = sizeof(bi);
    bi.biWidth = SIZE_X;
    bi.biHeight = SIZE_Y;
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = static_cast<DWORD>(pixels.size());

    std::ofstream file(filename, std::ios::binary);
    file.write(reinterpret_cast<const char *>(&bf), sizeof(bf));
    file.write(reinterpret_cast<const char *>(&bi), sizeof(bi));
    file.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
    file.close();
    return bool(file);
}

bool GenerateImages()
{
    if (!CreateDirectoryA(OUT_DIR, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return false;

    double umin = Pawn(Xmin, Ymin, Zmin), umax = umin;
    for (int k = 0; k < SIZE_Z; ++k)
        for (int j = 0; j < SIZE_Y; ++j)
            for (int i = 0; i < SIZE_X; ++i)
            {
                const double u = Pawn(Xmin + i * hx, Ymin + j * hy, Zmin + k * hz);
                if (u < umin)
                    umin = u;
                if (u > umax)
                    umax = u;
            }

    const int meta[] = {SIZE_Z, Xmin, Xmax, Ymin, Ymax, Zmin, Zmax, int(umin), int(umax)};
    std::vector<BYTE> pixels[IMAGE_COUNT];
    for (auto &image : pixels)
        image.resize(STRIDE * SIZE_Y);

    for (int k = 0; k < SIZE_Z; ++k)
    {
        const double z = Zmin + k * hz;
        for (int row = 0; row < SIZE_Y; ++row)
            for (int i = 0; i < SIZE_X; ++i)
            {
                const double x = Xmin + i * hx;
                const double y = Ymin + (SIZE_Y - 1 - row) * hy;
                double n[IMAGE_COUNT];
                Normal5(x, y, z, Pawn(x, y, z), n);
                for (int m = 0; m < IMAGE_COUNT; ++m)
                {
                    const DWORD color = static_cast<DWORD>((1.0 + n[m]) * PALETTE / 2.0 + 0.5);
                    SetBMPPixel(pixels[m], i, row, color);
                }
            }

        for (int m = 0; m < IMAGE_COUNT; ++m)
        {
            for (int i = 0; i < 9; ++i)
                SetBMPPixel(pixels[m], i, 0, meta[i] + META_OFFSET);
            if (!SaveBMP(LayerFileName(k + 1, m + 1), pixels[m]))
                return false;
        }
    }
    return true;
}

bool LoadBMPToHDC(const std::string &filename, HDC hdc, int x, int y)
{
    HBITMAP hBitmap = static_cast<HBITMAP>(LoadImageA(
        nullptr, filename.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION));
    if (!hBitmap)
        return false;

    HDC memDC = CreateCompatibleDC(hdc);
    bool drawn = false;
    if (memDC)
    {
        HGDIOBJ hOldBitmap = SelectObject(memDC, hBitmap);
        if (hOldBitmap)
        {
            drawn = StretchBlt(hdc, x, y, PREVIEW_SIZE, PREVIEW_SIZE,
                               memDC, 0, 0, SIZE_X, SIZE_Y, SRCCOPY);
            SelectObject(memDC, hOldBitmap);
        }
        DeleteDC(memDC);
    }
    DeleteObject(hBitmap);
    return drawn;
}

constexpr int MARGIN = 8, CELL_X = PREVIEW_SIZE + 8, CELL_Y = PREVIEW_SIZE + 23;

int APIENTRY WinMain(HINSTANCE This, HINSTANCE, LPSTR, int mode)
{
    WNDCLASS wc{};
    wc.hInstance = This;
    wc.lpszClassName = WinName;
    wc.lpfnWndProc = WndProc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClass(&wc))
        return 1;

    constexpr DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rect{0, 0, MARGIN + IMAGE_COUNT * CELL_X, MARGIN + ROW_COUNT * CELL_Y + 24};
    if (!AdjustWindowRect(&rect, style, FALSE))
        return 1;

    HWND hWnd = CreateWindow(WinName, _T("М-образы шахматной пешки"),
                             style, CW_USEDEFAULT, CW_USEDEFAULT,
                             rect.right - rect.left, rect.bottom - rect.top,
                             nullptr, nullptr, This, nullptr);
    if (!hWnd)
        return 1;
    ShowWindow(hWnd, mode);

    MSG msg{};
    BOOL result;
    while ((result = GetMessage(&msg, nullptr, 0, 0)) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    static int topLayer = SIZE_Z / 2;
    constexpr int lastStart = SIZE_Z - ROW_COUNT + 1;

    switch (message)
    {
    case WM_CREATE:
        if (!GenerateImages())
        {
            MessageBoxW(hWnd, L"Не удалось сохранить BMP в папку IMAGES_80.",
                        L"Лабораторная работа № 3", MB_OK | MB_ICONERROR);
            return -1;
        }
        return 0;

    case WM_KEYDOWN:
    {
        int layer = topLayer;
        switch (wParam)
        {
        case VK_LEFT:
            --layer;
            break;
        case VK_RIGHT:
            ++layer;
            break;
        case VK_PRIOR:
            layer -= ROW_COUNT;
            break;
        case VK_NEXT:
            layer += ROW_COUNT;
            break;
        case VK_HOME:
            layer = 1;
            break;
        case VK_END:
            layer = lastStart;
            break;
        default:
            return DefWindowProc(hWnd, message, wParam, lParam);
        }
        if (layer < 1)
            layer = 1;
        if (layer > lastStart)
            layer = lastStart;
        if (layer != topLayer)
        {
            topLayer = layer;
            InvalidateRect(hWnd, nullptr, TRUE);
        }
        return 0;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hWnd, &ps);
        SetBkMode(hdc, TRANSPARENT);
        bool loaded = true;
        for (int row = 0; row < ROW_COUNT; ++row)
            for (int m = 0; m < IMAGE_COUNT; ++m)
            {
                const int x = MARGIN + m * CELL_X;
                const int y = MARGIN + row * CELL_Y;
                const std::string path = LayerFileName(topLayer + row, m + 1);
                if (!LoadBMPToHDC(path, hdc, x, y))
                    loaded = false;
                const char *name = path.c_str() + sizeof(OUT_DIR);
                const int length = static_cast<int>(path.size() - sizeof(OUT_DIR));
                TextOutA(hdc, x, y + PREVIEW_SIZE + 1, name, length);
            }
        const std::wstring status = loaded
                                        ? L"Слои " + std::to_wstring(topLayer) + L"–" +
                                              std::to_wstring(topLayer + ROW_COUNT - 1) + L" из " +
                                              std::to_wstring(SIZE_Z) + L"     <-- -->  PgUp/PgDn"
                                        : L"Не удалось прочитать все М-образы.";
        TextOutW(hdc, MARGIN, MARGIN + ROW_COUNT * CELL_Y,
                 status.c_str(), static_cast<int>(status.size()));
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, message, wParam, lParam);
}
