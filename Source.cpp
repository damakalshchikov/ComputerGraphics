#include <windows.h>
#include <tchar.h>
#include <fstream>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>
#include <wincodec.h>
#include <map>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cwctype>

namespace fs = std::filesystem;
constexpr UINT WM_LAUNCH_VIEWER = WM_APP + 1;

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

// R-функция пешки. Внутри фигуры U > 0, на её поверхности U = 0.
double Pawn(double x, double y, double z)
{
    const double r2 = x * x + y * y;
    const double r = __builtin_sqrt(r2);
    const double head = 1.0 - r2 - (z - 7.0) * (z - 7.0);
    const double collar = 2.0 - r2 - 9.0 * (z - 6.0) * (z - 6.0);

    // У параболоида оставляем внутреннюю ветвь и отсекаем её по высоте.
    const double paraboloid = (7.0 / 16.0) * (r - 4.0) * (r - 4.0) - z;
    const double body = RAnd(RAnd(paraboloid, 4.0 - r), (z - 7.0 / 16.0) * (7.0 - z));
    const double base = RAnd(9.0 - r2, z * (0.8 - z));

    return 4.0 * ROr(ROr(base, body), ROr(collar, head));
}

// Четыре точки задают гиперплоскость. После вычитания первой строки
// из трёх остальных в определителе её коэффициенты выражаются через разности U.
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
    // Строки BMP идут снизу вверх, байты пикселя — B, G, R.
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

    // Определяем общий диапазон U перед записью метаданных слоёв.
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
            // Первые девять пикселей верхней строки зарезервированы под параметры LCG.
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

// Визуализатор из методических указаний к ЛР № 3.
// --- общее хранилище тома ---
// Структура объёма: трёхмерное поле значений (плотностей) в кубической сетке.
// По сути это "массив вокселей", с которым потом работает трассировка лучей.
struct Volume
{
    int W = 0, H = 0, D = 0; // размеры тома по осям X, Y, Z (в вокселях)
    std::vector<float> data; // [0..1] сами данные: W*H*D значений в диапазоне [0..1]
                             // Доступ к значению вокселя по целым координатам (x,y,z) с "зажимом" к границам.
    // Зажим нужен, чтобы при выходе за границы не получить краш, а брать крайнее
    // значение.
    float at(int x, int y, int z) const
    {
        if (x < 0)
            x = 0;
        if (y < 0)
            y = 0;
        if (z < 0)
            z = 0;
        if (x >= W)
            x = W - 1;
        if (y >= H)
            y = H - 1;
        if (z >= D)
            z = D - 1;
        // Переводим (x,y,z) в линейный индекс.
        // Это нужно, чтобы хранить 3D-данные в одном векторе.
        return data[(size_t)z * W * H + (size_t)y * W + x];
    }
    // Семплирование (выбор значения) в нормированных координатах (u,v,w) ∈ [0..1]
    // с трилинейной интерполяцией.
    //
    // Это нужно, чтобы:
    // 1) работать с томом в "единичном кубе" [0..1]^3, а не в индексах;
    // 2) плавно получать значения между вокселями (без "лестницы").

    float sample(float u, float v, float w) const
    { // трилинейная
        // Перевод из [0..1] в индексное пространство [0..W-1], [0..H-1], [0..D-1]
        float X = u * (W - 1), Y = v * (H - 1), Z = w * (D - 1);
        // Нижние (целые) индексы вокселя, внутри которого мы находимся
        int x0 = (int)floorf(X), y0 = (int)floorf(Y), z0 = (int)floorf(Z);
        // Верхние индексы (соседний воксель по каждой оси)
        int x1 = x0 + 1, y1 = y0 + 1, z1 = z0 + 1;
        // Доли внутри ячейки по каждой оси [0..1] — нужны для интерполяции.
        float tx = X - x0, ty = Y - y0, tz = Z - z0;
        // Удобный доступ к данным тома через at(), которая уже защищает от выхода за
        // границы.
        auto c = [&](int x, int y, int z)
        { return at(x, y, z); };
        // Сначала интерполируем по X на четырёх рёбрах
        float c00 = c(x0, y0, z0) * (1 - tx) + c(x1, y0, z0) * tx;
        float c01 = c(x0, y0, z1) * (1 - tx) + c(x1, y0, z1) * tx;
        float c10 = c(x0, y1, z0) * (1 - tx) + c(x1, y1, z0) * tx;
        float c11 = c(x0, y1, z1) * (1 - tx) + c(x1, y1, z1) * tx;

        // Затем интерполяция этих значений по Y — получаем два "столбика".
        float c0 = c00 * (1 - ty) + c10 * ty;
        float c1 = c01 * (1 - ty) + c11 * ty;
        // И наконец интерполяция по Z между двумя плоскостями.
        // В итоге получаем плавное значение внутри кубика 2×2×2 вокселей.
        return c0 * (1 - tz) + c1 * tz;
    }
} gVol;
// глобальный том, который будем визуализировать

// --- Параметры окна и рендеринга ---
// Эти переменные управляют размером итогового изображения и параметрами трассировки
// лучей.
static int gImgW = 960, gImgH = 540; // размер выходного изображения в
// пикселях
static float gIso = 0.5f, gStep = 1.f / 256.f; // изоуровень (порог) и шаг луча по
// объёму
static std::vector<uint32_t> gPixels; // буфер пикселей кадра в формате ARGB
// (или близком)

// GDI-структуры для вывода картинки. Нужны для связи нашего буфера с оконным HDC.
static BITMAPINFO gBI = {};
static HBITMAP gDIB = nullptr;
static HWND gViewer = nullptr;
static void *gBits = nullptr; // указатель на сырые пиксели в DIB-секции

// --- Структуры и функции для загрузки изображения через WIC ---
// Эта структура хранит обычное 2D-изображение в формате RGBA.
struct Image
{
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

// Загрузка изображения из файла (bmp/png/jpg/jpeg) с помощью WIC в формат RGBA
// 32bpp.
//
// Это делается для того, чтобы:
// - принимать разные форматы файлов;
// - привести всё к единому виду (RGBA), удобному для дальнейшей обработки.
static bool LoadImageWIC(const std::wstring &path, Image &out)
{
    IWICImagingFactory *fac = nullptr;
    IWICBitmapDecoder *dec = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *conv = nullptr;

    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac));
    if (SUCCEEDED(hr))
        hr = fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &dec);
    if (SUCCEEDED(hr))
        hr = dec->GetFrame(0, &frame);
    if (SUCCEEDED(hr))
        hr = fac->CreateFormatConverter(&conv);
    if (SUCCEEDED(hr))
        hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                              nullptr, 0.f, WICBitmapPaletteTypeCustom);

    UINT w = 0, h = 0;
    if (SUCCEEDED(hr))
        hr = conv->GetSize(&w, &h);
    if (SUCCEEDED(hr))
    {
        out.w = static_cast<int>(w);
        out.h = static_cast<int>(h);
        out.rgba.resize(size_t(w) * h * 4);
        hr = conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.rgba.size()), out.rgba.data());
    }

    if (conv)
        conv->Release();
    if (frame)
        frame->Release();
    if (dec)
        dec->Release();
    if (fac)
        fac->Release();
    return SUCCEEDED(hr);
}
// --- поиск наборов 1 (M1)..(M5).BMP (M6 игнорируем) ---
// Для каждого номера K ищем файлы вида "K ... (M1).bmp", "K ... (M2).bmp", ... "K
// ... (M5).bmp".
// Это нужно, чтобы автоматически собрать из файлов полный набор данных для каждого
// среза.
struct SliceFiles
{
    int index = 0;     // индекс (номер среза по Z)
    std::wstring M[6]; // пути к файлам M1..M6 (используем только 1..5)
};

// Вспомогательная функция: извлекает число (индекс) из имени файла.
// Это позволяет привязать набор файлов к конкретному номеру среза.
static int ExtractIndex(const std::wstring &name)
{
    int k = 0;
    swscanf_s(name.c_str(), L"%d", &k);
    return k;
}
// Поиск всех наборов M1..M5 в указанной папке.
// Результат — массив SliceFiles, отсортированный по индексу.
static std::vector<SliceFiles> FindSlices(const std::wstring &folder)
{
    std::vector<SliceFiles> out;
    std::map<int, SliceFiles> mapk; // по индексу среза храним наборы M*

    // Перебираем все элементы директории, чтобы найти подходящие файлы.
    std::error_code ec;
    fs::directory_iterator entries(folder, ec);
    if (ec)
        return out;
    for (auto &e : entries)
    {
        if (!e.is_regular_file())
            continue;

        auto p = e.path();
        auto fname = p.filename().wstring();
        auto ext = p.extension().wstring();

        // Приводим расширение к нижнему регистру, чтобы сравнение было
        // нечувствительным к регистру.
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

        // Отбираем только изображения нужных форматов.
        if (ext != L".bmp" && ext != L".png" && ext != L".jpg" && ext != L".jpeg")
            continue;

        // Ищем в имени шаблон "(M1)".."(M6)".
        size_t lb = fname.find(L"(M");
        size_t rb = fname.find(L")", lb);
        if (lb == std::wstring::npos || rb == std::wstring::npos || rb - lb < 3)
            continue;

        // Выделяем номер M (1..6). Он определяет тип снимка (M1..M5).
        int m = fname[lb + 2] - L'0';
        if (m < 1 || m > 6)
            continue;

        // Извлекаем индекс среза из начала имени (до скобок).
        int k = ExtractIndex(fname);
        if (k <= 0)
            continue;

        // Берём (или создаём) запись для этого индекса,
        // чтобы сгруппировать M1..M5 по одному номеру.
        auto &rec = mapk[k];
        rec.index = k;
        rec.M[m - 1] = p.wstring();
    }

    // Оставляем только те наборы, где есть все M1..M5.
    // Это нужно, чтобы том строился только из полных наборов данных.
    for (auto &kv : mapk)
    {
        bool ok = true;
        for (int i = 0; i < 5; ++i)
            if (kv.second.M[i].empty())
            {
                ok = false;
                break;
            }
        if (ok)
            out.push_back(kv.second);
    }

    // Сортируем по индексу (по Z), чтобы слои шли в правильном порядке.
    std::sort(out.begin(), out.end(), [](auto &a, auto &b)
              { return a.index <
                       b.index; });
    return out;
}
// Упаковка RGB 8+8+8 в одно целое 24-битное значение (0x00BBGGRR).
// Это пригодится при чтении метаданных, закодированных в цветах.
static inline int RGB24_to_int(uint8_t r, uint8_t g, uint8_t b)
{
    return (int)r + ((int)g << 8) + ((int)b << 16);
}

// --- Кодирование служебной информации (meta) в первых 9 пикселях строки ---
// meta хранит параметры физического пространства и диапазон u1,
// закодированные в первых 9 пикселях изображения.
struct Meta
{
    int layers = 0;
    int xmin = 0, xmax = 0;
    int ymin = 0, ymax = 0;
    int zmin = 0, zmax = 0;
    int umin = 0, umax = 0;
};
// Декодирование meta из картинки (первые 9 пикселей).
// Это нужно, чтобы:
// - восстановить физические размеры области (xmin..xmax и т.п.);
// - узнать диапазон значений u1 для нормировки.
static Meta DecodeMeta(const Image &img)
{
    // getv(i) читает i-й пиксель, превращает RGB в число и смещает диапазон,
    // т.к. в цвет записано значение + константа (1<<23).
    auto getv = [&](int i) -> int
    {
        const uint8_t *p = &img.rgba[(size_t)i * 4];
        return RGB24_to_int(p[0], p[1], p[2]) - (1 << 23);
    };

    Meta m;
    m.layers = getv(0);
    m.xmin = getv(1);
    m.xmax = getv(2);
    m.ymin = getv(3);
    m.ymax = getv(4);
    m.zmin = getv(5);
    m.zmax = getv(6);
    m.umin = getv(7);
    m.umax = getv(8);
    return m;
}

// --- Сборка трёхмерного тома по значению u1 из наборов M1..M5 ---
//
// Идея: каждое пятёрка картинок M1..M5 соответствует одному "слою" по Z.
// Из них восстанавливается значение u1(x,y,z), которое потом нормируется и
// кладётся в Volume как плотность (для визуализации).
static bool BuildVolumeFromFolder(const std::wstring &folder, Volume &V)
{
    auto slices = FindSlices(folder);
    if (slices.empty())
    {
        MessageBoxW(nullptr, L"В IMAGES нет полных наборов M1..M5", L"Ошибка",
                    MB_ICONERROR);
        return false;
    }

    // Читаем первый файл M1, чтобы узнать размер изображений и метаданные.
    Image first;
    if (!LoadImageWIC(slices[0].M[0], first))
    {
        MessageBoxW(nullptr, L"Не прочитан первый M1", L"Ошибка", MB_ICONERROR);
        return false;
    }

    if (first.w < 9 || first.h < 2)
        return false;
    Meta meta = DecodeMeta(first);
    if (meta.layers != static_cast<int>(slices.size()) ||
        meta.xmin >= meta.xmax || meta.ymin >= meta.ymax ||
        meta.zmin >= meta.zmax || meta.umin >= meta.umax)
        return false;
    for (size_t i = 0; i < slices.size(); ++i)
        if (slices[i].index != static_cast<int>(i + 1))
            return false;

    // Размеры тома: ширина/высота как у изображений, глубина = числу наборов
    // (слоёв).
    int W = first.w, H = first.h, D = (int)slices.size();
    V.W = W;
    V.H = H;
    V.D = D;
    V.data.assign((size_t)W * H * D, 0.f); // выделяем память под все воксели

    // Восстанавливаем физические координаты области (в реальных единицах).
    double xmin = meta.xmin, xmax = meta.xmax;
    double ymin = meta.ymin, ymax = meta.ymax;
    double zmin = meta.zmin, zmax = meta.zmax;

    // Шаги по каждой координате — нужны, чтобы для каждого пикселя узнать (x,y,z) в
    // мировом пространстве.
    double kx = (xmax - xmin) / double(W);
    double ky = (ymax - ymin) / double(H);
    double kz = (zmax - zmin) / double(D);

    // Диапазон u1 (в исходной математической задаче).
    // Он нужен для нормировки u1 → [0..1].
    double umin = meta.umin, umax = meta.umax;
    if (umax == umin)
        umax = umin + 1; // защита от деления на ноль

    // Функция для вычисления индекса в линейном массиве по (x,y,z).
    // Это облегчает запись плотности в нужный воксель.
    auto IDX = [&](int x, int y, int z) -> size_t
    {
        return (size_t)z * W * H + (size_t)y * W + x;
    };

    Image mimg[5]; // здесь будем хранить M1..M5 для текущего слоя z

    // Проходим по всем слоям (по индексу z).
    for (int z = 0; z < D; ++z)
    {
        // Загружаем изображения M1..M5 для данного z.
        // Каждое M* несёт часть информации для восстановления u1.
        for (int m = 0; m < 5; ++m)
            if (!LoadImageWIC(slices[z].M[m], mimg[m]) || mimg[m].w != W || mimg[m].h != H)
                return false;

        // Проходим по всем пикселям слоя по Y.
        for (int yi = 0; yi < H; ++yi)
        {
            // j — "перевёрнутая" координата по Y.
            // Так мы совмещаем направление оси Y в картинке и в объёме.
            int j = H - 1 - yi;
            double yw = ymin + double(j) * ky; // физическая координата y

            // И по X.
            for (int x = 0; x < W; ++x)
            {
                double xw = xmin + double(x) * kx; // физическая координата x
                double zw = zmin + double(z) * kz; // физическая координата z

                // Читаем 5 цветов из M1..M5 для одной и той же точки (x,y).
                // Каждый C[m] — это закодированный коэффициент n1..n5.
                // У первых девяти пикселей верхней строки цвет хранит метаданные.
                // Берём соседний пиксель по Y и используем его физическую координату.
                const int sampleRow = (yi == 0 && x < 9) ? 1 : yi;
                const double sampleY = yw - (sampleRow - yi) * ky;
                int C[5];
                for (int m = 0; m < 5; ++m)
                {
                    const uint8_t *p = &mimg[m].rgba[((size_t)sampleRow * W + x) * 4];
                    C[m] = RGB24_to_int(p[0], p[1], p[2]);
                }

                // P = максимальное значение 24 бит (2^24 - 1).
                const double P = 16777215.0;

                // Преобразуем цвет в числа n1..n5 примерно в диапазоне [-1..1].
                // Эти n1..n5 — коэффициенты в формуле для u1(x,y,z).
                double n1 = (2.0 * C[0] - P) / P;
                double n2 = (2.0 * C[1] - P) / P;
                double n3 = (2.0 * C[2] - P) / P;
                double n4 = (2.0 * C[3] - P) / P;
                double n5 = (2.0 * C[4] - P) / P;

                // Если n4 почти ноль, слегка "подтолкнём" его, чтобы избежать
                // деления на 0.
                if (fabs(n4) < 1e-8)
                    n4 = (n4 >= 0 ? 1e-8 : -1e-8);

                // Восстанавливаем значение u1 в точке (xw,yw,zw).
                // Формула получается из исходной системы уравнений:
                // n1*x + n2*y + n3*z + n4*u1 + n5 = 0 → u1 = ...
                double u1 = -(n1 / n4) * xw - (n2 / n4) * sampleY - (n3 / n4) * zw - (n5 / n4);

                // Нормируем u1 в диапазон [0..1], чтобы хранить его в виде
                // "плотности".
                // Это нужно для дальнейшей визуализации (изоповерхности, освещение
                // и т.п.).
                double dens = (u1 - umin) / (umax - umin);
                if (dens < 0)
                    dens = 0;
                if (dens > 1)
                    dens = 1;

                // Записываем плотность в том (воксель) по индексам (x,j,z).
                V.data[IDX(x, j, z)] = (float)dens;
            }
        }
    }

    // Выбираем изоуровень по u1=0 и тоже переводим его в [0..1].
    // Это значение gIso потом используется трассировщиком лучей, чтобы искать
    // поверхность u1=0.
    gIso = (float)((0.0 - umin) / (umax - umin));
    if (gIso < 0)
        gIso = 0;
    if (gIso > 1)
        gIso = 1;
    return true;
}
// ---- аксонометрия (задаём направление взгляда и базис камеры) ----

// Задаёт направление взгляда D в аксонометрии (по диагонали куба: (1,1,-1)).
// То есть камера смотрит "под 45°" ко всем осям, что даёт классический
// аксонометрический вид.
static void axon_dir(float D[3])
{
    float x = 1.f, y = 1.f, z = -1.f;
    float L = sqrtf(x * x + y * y + z * z); // длина вектора
    D[0] = x / L;
    D[1] = y / L;
    D[2] = z / L;
}

// По направлению D строим ортонормированный базис камеры: R (право), U (вверх).
// Это нужно, чтобы:
// - в координатах камеры задать плоскость проекции;
// - правильно переводить координаты пикселя (vx,vy) в луч в 3D-пространстве.
static void axon_basis(const float D[3], float R[3], float U[3])
{
    float up[3] = {0, 0, 1}; // Пешка построена вдоль Z.
    float dot = D[0] * up[0] + D[1] * up[1] + D[2] * up[2];

    // Если D почти совпадает с "обычным" up, выбираем другой вектор up,
    // чтобы векторное произведение не выродилось.
    if (fabs(dot) > 0.99f)
    {
        up[0] = 1;
        up[1] = 0;
        up[2] = 0;
    }

    // R = up × D (вектор вправо).
    R[0] = up[1] * D[2] - up[2] * D[1];
    R[1] = up[2] * D[0] - up[0] * D[2];
    R[2] = up[0] * D[1] - up[1] * D[0];

    // Нормируем R, чтобы он был единичным.
    float rl = sqrtf(R[0] * R[0] + R[1] * R[1] + R[2] * R[2]);
    if (rl < 1e-6f)
        rl = 1.f;
    R[0] /= rl;
    R[1] /= rl;
    R[2] /= rl;

    // U = D × R (вектор вверх, ортогональный D и R).
    // Так получаем полный ортонормированный базис камеры.
    U[0] = D[1] * R[2] - D[2] * R[1];
    U[1] = D[2] * R[0] - D[0] * R[2];
    U[2] = D[0] * R[1] - D[1] * R[0];
}

// Пересечение луча ro+rd*t с оси-параллельным коробом [bmin,bmax] (алгоритм "slab
// method").
// Это нужно, чтобы ограничить трассировку луча только внутренностью куба с объёмом,
// а не интегрировать "до бесконечности".
static bool rayBox(const float ro[3], const float rd[3], const float bmin[3], const float bmax[3], float &t0, float &t1)
{
    float tmin = -1e9f, tmax = +1e9f; // начальный "бесконечный" интервал

    for (int i = 0; i < 3; ++i)
    {
        // Если компонент луча rd[i] почти нулевой — подменяем малым числом,
        // чтобы не делить на 0 при вычислении 1/rd[i].
        float rdi = (fabsf(rd[i]) < 1e-8f) ? ((rd[i] >= 0) ? 1e-8f : -1e-8f) : rd[i];
        float inv = 1.f / rdi;

        // ta и tb — значения t на пересечении луча с "минимальной" и "максимальной"
        // плоскостями по оси i.
        float ta = (bmin[i] - ro[i]) * inv, tb = (bmax[i] - ro[i]) * inv;
        float tn = fminf(ta, tb), tf = fmaxf(ta, tb);

        // Пересекаем интервалы по всем осям.
        tmin = fmaxf(tmin, tn);
        tmax = fminf(tmax, tf);
        if (tmax < tmin)
            return false; // если интервалы не пересекаются, луч не
                          // попадает в короб
    }

    // В t0 и t1 возвращаем промежуток, на котором луч внутри куба.
    t0 = tmin;
    t1 = tmax;
    return true;
}

// Вычисление градиента (приближённой нормали) в точке p (в нормированных
// координатах [0..1]^3).
// Это используется для освещения: нормаль поверхности нужна в формуле освещения
// (Ламберта/Фонга).
static void gradient(const Volume &V, float p[3], float g[3])
{
    // Малые смещения по каждой оси (чем больше том, тем меньше шаг).
    // Так мы берём значения чуть левее/правее, чтобы посчитать производную.
    float ex = 1.f / std::max(256, V.W),
          ey = 1.f / std::max(256, V.H),
          ez = 1.f / std::max(256, V.D);
    // Центральные разности по каждой оси: f(x+dx) - f(x-dx).
    float dx = V.sample(p[0] + ex, p[1], p[2]) - V.sample(p[0] - ex, p[1], p[2]);
    float dy = V.sample(p[0], p[1] + ey, p[2]) - V.sample(p[0], p[1] - ey, p[2]);
    float dz = V.sample(p[0], p[1], p[2] + ez) - V.sample(p[0], p[1], p[2] - ez);

    // Нормируем вектор градиента, чтобы получить единичную нормаль.
    float n = sqrtf(dx * dx + dy * dy + dz * dz);
    if (n < 1e-6f)
        n = 1.f;
    g[0] = -dx / n;
    g[1] = -dy / n;
    g[2] = -dz / n;
}
// Основная функция рендеринга кадра в буфер gPixels.
// Здесь реализуется трассировка лучей через объём и поиск изоповерхности u1 = gIso.
static void renderFrame()
{
    // Гарантируем, что буфер пикселей имеет нужный размер.
    // Если окно было изменено, мы пересоздаём буфер.
    if (gPixels.size() != (size_t)gImgW * gImgH)
        gPixels.assign((size_t)gImgW * gImgH, 0);

    // Границы куба объёма в мировых координатах.
    // Здесь предполагаем, что том "зажат" в куб [-0.5;0.5]^3.
    const float bmin[3] = {-0.5f, -0.5f, -0.5f},
                bmax[3] = {0.5f, 0.5f, 0.5f};

    // Направление взгляда и базис камеры.
    float D[3];
    axon_dir(D);
    float R[3], U[3];
    axon_basis(D, R, U);

    // Размер "виртуального экрана" в мировых координатах.
    // halfW — половина ширины, halfH — половина высоты.
    float halfW = 0.9f;
    float halfH = halfW * (float)gImgH / (float)gImgW;
    const float centerY = -0.12f; // Центрируем пешку по высоте кадра.

    // Расстояние плоскости экрана от камеры вдоль направления -D.
    // Чем больше значение, тем "дальше" камера от объёма.
    float planeOff = 2.0f;

    // Направление источника света (L).
    // Нормируем его, чтобы использовать в скалярных произведениях.
    float Ld[3] = {-0.5f, -0.7f, 0.8f};
    float Ln = sqrtf(Ld[0] * Ld[0] + Ld[1] * Ld[1] + Ld[2] * Ld[2]);
    for (int i = 0; i < 3; ++i)
        Ld[i] /= Ln;

    // Для каждого пикселя изображения формируем луч и ищем пересечение с
    // поверхностью u1=gIso.
    for (int y = 0; y < gImgH; ++y)
    {
        // Нормированные координаты по вертикали [-1..1], центр пикселя сдвигаем на
        // +0.5.
        float vy = ((y + 0.5f) / gImgH * 2.f - 1.f);

        for (int x = 0; x < gImgW; ++x)
        {
            // Нормированные координаты по горизонтали [-1..1].
            float vx = ((x + 0.5f) / gImgW * 2.f - 1.f);

            // Положение начала луча (камера) для данного пикселя.
            // Это точка на плоскости экрана, откуда пойдёт луч вдоль D.
            float ro[3] = {
                R[0] * (vx * halfW) + U[0] * (centerY - vy * halfH) - D[0] * planeOff,
                R[1] * (vx * halfW) + U[1] * (centerY - vy * halfH) - D[1] * planeOff,
                R[2] * (vx * halfW) + U[2] * (centerY - vy * halfH) - D[2] * planeOff};

            // Направление луча — одинаковое для всех пикселей (параллельная
            // проекция).
            float rd[3] = {D[0], D[1], D[2]};

            // Цвет по умолчанию (фон, если луч не пересечёт изоповерхность).
            uint32_t out = 0xFF141216;

            float t0, t1;
            // Сначала ограничиваем луч коробом объёма,
            // чтобы знать, на каком отрезке по t он внутри тома.
            if (rayBox(ro, rd, bmin, bmax, t0, t1))
            {

                // Функция переводит мировые координаты точки P в нормированные uvw
                // ∈ [0..1]^3.
                // Это нужно, чтобы использовать Volume::sample().
                auto toUV = [&](const float P[3], float uvw[3])
                {
                    uvw[0] = (P[0] - bmin[0]) / (bmax[0] - bmin[0]);
                    uvw[1] = (P[1] - bmin[1]) / (bmax[1] - bmin[1]);
                    uvw[2] = (P[2] - bmin[2]) / (bmax[2] - bmin[2]);
                };

                // Точка входа луча в короб.
                float P0[3] = {ro[0] + rd[0] * t0, ro[1] + rd[1] * t0, ro[2] + rd[2] * t0};
                float uv0[3];
                toUV(P0, uv0);

                // vPrev — значение плотности в точке входа.
                // Оно нужно для поиска перехода через порог gIso.
                float vPrev = gVol.sample(uv0[0], uv0[1], uv0[2]);

                float prevT = t0;
                bool hit = false;                      // флаг, что нашли пересечение с
                                                       // изоповерхностью
                float hitP[3] = {P0[0], P0[1], P0[2]}; // точка попадания (если
                                                       // найдём)

                // Ограничиваем максимальное число шагов по лучу, чтобы не уйти в
                // бесконечный цикл.
                int maxSteps = std::min(4096, (int)ceil((t1 - t0) / std::max(1e-6f,
                                                                             gStep)));

                float t = t0;

                // Идём по лучу шагами gStep от t0 до t1,
                // пока не найдём место, где значение пересекает порог gIso.
                for (int s = 0; s < maxSteps; ++s)
                {
                    t += gStep;
                    if (t > t1)
                        break; // вышли за пределы куба

                    float P[3] = {ro[0] + rd[0] * t, ro[1] + rd[1] * t, ro[2] + rd[2] * t};
                    float uv[3];
                    toUV(P, uv);
                    float v = gVol.sample(uv[0], uv[1], uv[2]); // значение
                                                                // плотности в текущей точке

                    // Если знак (vPrev - gIso) и (v - gIso) разный или один из них
                    // ноль,
                    // значит на отрезке между prevT и t мы пересекли
                    // изоповерхность.
                    if ((vPrev - gIso) * (v - gIso) <= 0.f)
                    {
                        // Уточняем положение пересечения линейной интерполяцией по
                        // t.
                        float a = (gIso - vPrev) / ((v - vPrev) == 0 ? 1e-6f : (v - vPrev));
                        a = (a < 0 ? 0 : (a > 1 ? 1 : a));
                        float tHit = prevT + (t - prevT) * a;

                        // Сохраняем точку пересечения hitP и выставляем флаг hit.
                        hitP[0] = ro[0] + rd[0] * tHit;
                        hitP[1] = ro[1] + rd[1] * tHit;
                        hitP[2] = ro[2] + rd[2] * tHit;
                        hit = true;
                        break;
                    }
                    // Сдвигаем "предыдущее" значение на текущее и двигаемся дальше.
                    prevT = t;
                    vPrev = v;
                }

                // Если изоповерхность была найдена, считаем освещение в точке hitP.
                if (hit)
                {
                    // Переводим точку в координаты [0..1]^3 и вычисляем нормаль
                    // (градиент).
                    float uv[3];
                    toUV(hitP, uv);
                    float N[3];
                    gradient(gVol, uv, N);

                    // Диффузное освещение: N·L, не меньше нуля.
                    float NL = std::max(0.f, N[0] * Ld[0] + N[1] * Ld[1] + N[2] * Ld[2]);

                    // Вектор на камеру (V = -D), нужен для блика.
                    float Vv[3] = {-D[0], -D[1], -D[2]};

                    // Отражённый луч Rr = отражение L относительно N.
                    float Rr[3] = {2 * (N[0] * NL) - Ld[0], 2 * (N[1] * NL) - Ld[1], 2 * (N[2] * NL) - Ld[2]};

                    // Блик: R·V в степени (32) — чем больше степень, тем "жёстче"
                    // блик.
                    float RV = std::max(0.f, Rr[0] * Vv[0] + Rr[1] * Vv[1] + Rr[2] * Vv[2]);
                    float spec = powf(RV, 32.f);

                    auto sat = [](float c)
                    { return c < 0 ? 0 : (c > 1 ? 1 : c); };

                    // Формируем итоговый цвет: базовая яркость + диффуз + блик.
                    // Оттенок выбран серо-зелёный для приятного вида.
                    uint8_t R8 = (uint8_t)(sat(0.15f + 0.85f * NL + 0.25f * spec) *
                                           255);
                    uint8_t G8 = R8;
                    uint8_t B8 = (uint8_t)(sat(0.18f + 0.90f * NL + 0.25f * spec) *
                                           255);

                    // Запаковываем ARGB (A=255, R,G,B).
                    out = (0xFFu << 24) | (R8 << 16) | (G8 << 8) | (B8);
                }
            }

            // Записываем результат в буфер кадра.
            gPixels[(size_t)y * gImgW + x] = out;
        }
    }
}
// Создание DIB-секции нужного размера для вывода картинки через GDI.
//
// Это делается для того, чтобы:
// - иметь участок памяти (gBits), куда можно напрямую записывать пиксели;
// - привязать эту память к HBITMAP и нарисовать её в окне.
static void createDIB(HDC h)
{
    // Если была старая DIB — удаляем её, чтобы не было утечки ресурсов.
    if (gDIB)
    {
        DeleteObject(gDIB);
        gDIB = nullptr;
        gBits = nullptr;
    }

    // Заполняем заголовок BITMAPINFO — описываем формат нашей DIB-картинки.
    gBI.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    gBI.bmiHeader.biWidth = gImgW;
    gBI.bmiHeader.biHeight = -gImgH; // отрицательная высота — строка 0 вверху (top-
                                     // down).
    gBI.bmiHeader.biPlanes = 1;
    gBI.bmiHeader.biBitCount = 32;
    gBI.bmiHeader.biCompression = BI_RGB;

    // Создаём DIB-секцию и получаем указатель на пиксели (gBits).
    gDIB = CreateDIBSection(h, &gBI, DIB_RGB_COLORS, &gBits, nullptr, 0);
}

// Копирование пикселей из gPixels в gBits и вывод на экран (с возможным
// масштабированием).
static void present(HDC h, RECT rc)
{
    if (!gBits)
        return;

    auto *dst = static_cast<uint32_t *>(gBits);
    std::copy(gPixels.begin(), gPixels.end(), dst);

    // Рисуем DIB на контексте окна с растяжением под текущий размер окна.
    // Это позволяет независимо менять размер окна и картинку.
    StretchDIBits(h,
                  0, 0, rc.right - rc.left, rc.bottom - rc.top, // куда выводим в окне
                  0, 0, gImgW, gImgH,                           // откуда берём из DIB
                  gBits, &gBI, DIB_RGB_COLORS, SRCCOPY);
}
// Оконная процедура для viewer-а аксонометрии.
// Здесь обрабатываются сообщения Windows (создание, изменение размера, перерисовка,
// уничтожение окна).
LRESULT CALLBACK ViewerProc(HWND w, UINT m, WPARAM W, LPARAM L)
{
    switch (m)
    {
    case WM_CREATE:
    {
        // При создании окна создаём DIB нужного размера.
        // Это нужно, чтобы сразу иметь буфер для рисования.
        HDC h = GetDC(w);
        createDIB(h);
        ReleaseDC(w, h);
        return 0;
    }
    case WM_SIZE:
    {
        // При изменении размера окна меняем размер картинки и пересоздаём DIB,
        // чтобы вывод всегда был "во весь клиентский прямоугольник".
        gImgW = LOWORD(L);
        gImgH = HIWORD(L);
        HDC h = GetDC(w);
        if (gImgW > 0 && gImgH > 0)
            createDIB(h);
        ReleaseDC(w, h);
        InvalidateRect(w, nullptr, FALSE); // запрашиваем перерисовку окна
        return 0;
    }
    case WM_PAINT:
    {
        // При перерисовке:
        // 1) рендерим новый кадр (renderFrame);
        // 2) выводим его на экран (present).
        PAINTSTRUCT ps;
        HDC h = BeginPaint(w, &ps);
        RECT rc;
        GetClientRect(w, &rc);
        if (gImgW > 0 && gImgH > 0)
        {
            renderFrame();
            present(h, rc);
        }
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY:
    {
        gViewer = nullptr;
        // При закрытии окна освобождаем GDI-ресурсы,
        // чтобы не было утечек (DC, DIB).
        if (gDIB)
        {
            DeleteObject(gDIB);
            gDIB = nullptr;
            gBits = nullptr;
        }
        return 0;
    }
    }
    // Всё, что не обработали сами — передаём стандартной оконной процедуре.
    return DefWindowProc(w, m, W, L);
}

// Создание и показ окна просмотра аксонометрии.
// Эта функция регистрирует класс окна и создаёт конкретный экземпляр окна
// визуализатора.
static void OpenViewerWindow(HINSTANCE hInst, HWND owner)
{
    const wchar_t *C = L"VolViewerWnd";

    // Заполняем структуру класса окна.
    // Здесь мы привязываем наш ViewerProc как "мозг" окна.
    WNDCLASSW wc{};
    wc.lpfnWndProc = ViewerProc; // функция обработки сообщений
    wc.hInstance = hInst;
    wc.lpszClassName = C;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);

    // Регистрируем класс окна в системе, чтобы его можно было создать.
    RegisterClassW(&wc);

    // Задаём начальный размер клиентской области 960x540,
    // а AdjustWindowRect добавляет рамки/заголовок окна.
    RECT r{0, 0, 960, 540};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);

    // Создаём окно с указанным классом и заголовком.
    gViewer = CreateWindowW(
        C, L"Аксонометрия шахматной пешки (u1=0)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top,
        owner, nullptr, hInst, nullptr);

    // Показываем и обновляем окно, чтобы оно сразу отрисовалось.
    if (gViewer)
    {
        ShowWindow(gViewer, SW_SHOW);
        UpdateWindow(gViewer);
    }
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
        PostMessage(hWnd, WM_LAUNCH_VIEWER, 0, 0);
        return 0;

    case WM_LAUNCH_VIEWER:
    {
        if (gViewer)
        {
            ShowWindow(gViewer, SW_RESTORE);
            SetForegroundWindow(gViewer);
            return 0;
        }
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr))
        {
            MessageBoxW(hWnd, L"Не удалось инициализировать WIC.", L"Визуализатор", MB_ICONERROR);
            return 0;
        }
        const bool built = BuildVolumeFromFolder(fs::path(OUT_DIR).wstring(), gVol);
        CoUninitialize();
        if (built)
            OpenViewerWindow(reinterpret_cast<HINSTANCE>(GetWindowLongPtr(hWnd, GWLP_HINSTANCE)), hWnd);
        else
            MessageBoxW(hWnd, L"Не удалось построить том из IMAGES_80.", L"Визуализатор", MB_ICONERROR);
        return 0;
    }

    case WM_KEYDOWN:
    {
        int layer = topLayer;
        switch (wParam)
        {
        case 'V':
            PostMessage(hWnd, WM_LAUNCH_VIEWER, 0, 0);
            return 0;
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
                                              std::to_wstring(SIZE_Z) + L"    ← →  PgUp/PgDn    V — 3D"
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
