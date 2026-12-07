// IconErzeugen.cpp – Bau-Werkzeug: schreibt das Programm-Icon (.ico) aus der Hunde-Vektorgrafik.
// Aufruf: IconErzeugen.exe <ziel.ico>
#include "DogGraphics.h"

#include <cstdio>
#include <vector>

using namespace Gdiplus;

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    GdiplusStartupInput eingabe;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &eingabe, nullptr);
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    const int groessen[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    std::vector<std::vector<BYTE>> bilder;
    for (int s : groessen) {
        Bitmap bild(s, s, PixelFormat32bppARGB);
        {
            Graphics g(&bild);
            wd::HundAbzeichenZeichnen(g, s, wd::HundZustand::Wachsam);
        }
        IStream* strom = nullptr;
        if (CreateStreamOnHGlobal(nullptr, TRUE, &strom) != S_OK || bild.Save(strom, &png) != Ok) return 2;
        STATSTG info{};
        strom->Stat(&info, STATFLAG_NONAME);
        std::vector<BYTE> daten(static_cast<size_t>(info.cbSize.QuadPart));
        LARGE_INTEGER null{};
        strom->Seek(null, STREAM_SEEK_SET, nullptr);
        ULONG gelesen = 0;
        strom->Read(daten.data(), static_cast<ULONG>(daten.size()), &gelesen);
        strom->Release();
        bilder.push_back(std::move(daten));
    }
    GdiplusShutdown(token);

    FILE* f = nullptr;
    if (_wfopen_s(&f, argv[1], L"wb") != 0) return 3;
    auto w8 = [&](int v) { fputc(v & 0xFF, f); };
    auto w16 = [&](int v) { w8(v); w8(v >> 8); };
    auto w32 = [&](unsigned v) { w16(static_cast<int>(v & 0xFFFF)); w16(static_cast<int>(v >> 16)); };
    const int n = static_cast<int>(bilder.size());
    w16(0); w16(1); w16(n);
    unsigned versatz = 6 + 16u * n;
    for (int i = 0; i < n; ++i) {
        w8(groessen[i]); w8(groessen[i]); // 256 wird als 0 gespeichert
        w8(0); w8(0); w16(1); w16(32);
        w32(static_cast<unsigned>(bilder[i].size()));
        w32(versatz);
        versatz += static_cast<unsigned>(bilder[i].size());
    }
    for (const auto& b : bilder) fwrite(b.data(), 1, b.size(), f);
    fclose(f);
    return 0;
}
