// Prueba celular_usb.cpp sin celular. La corre linux/pruebas/probar.sh
#include "../aaudio/celular_usb.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
static int64_t ya() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
#define COMPROBAR(x) do { if (!(x)) { std::printf("MAL: %s (línea %d)\n", #x, __LINE__); return 1; } } while (0)
int main(int, char **v)
{
    const std::string modo = v[1];
    const auto l = CelularUsb::enchufados();
    COMPROBAR(l.size() == 1 && l[0].serie == "PRUEBA1" && l[0].id == CelularUsb::kPrimerId);
    COMPROBAR(!CelularUsb::buscar(5) && !CelularUsb::buscar(CelularUsb::kPrimerId + 1));
    const auto c = CelularUsb::buscar(l[0].id);
    c->conectar();
    c->usar(true);
    int64_t cursor = c->total(), desde = cursor;
    std::vector<int16_t> todo, parte(240);
    const int64_t fin = ya() + 4000000000LL;
    int n = 0;
    while (ya() < fin && n >= 0) {
        n = c->leer(cursor, parte.data(), 240, 100);
        if (n > 0) todo.insert(todo.end(), parte.begin(), parte.begin() + n);
    }
    c->usar(false);
    std::printf("%s: %zu cuadros, estado %d, error \"%s\"\n", v[1], todo.size(), int(c->estado()), CelularUsb::ultimoError().c_str());
    if (modo == "falla" || modo == "sinpermiso") { COMPROBAR(n == -1 && todo.empty() && !CelularUsb::ultimoError().empty()); return 0; }
    COMPROBAR(todo.size() > 48000);
    for (size_t i = 0; i < todo.size(); ++i)          // ni un cuadro perdido ni cambiado
        COMPROBAR(std::abs(todo[i] - int(8000 * std::sin(double(i) * 2 * M_PI * 440 / 48000))) <= 1);
    if (modo == "corta") {                            // y se puede volver a conectar
        COMPROBAR(n == -1);
        c->conectar();
        for (int k = 0; k < 40 && c->estado() == CelularUsb::Conectando; ++k) c->leer(cursor, parte.data(), 240, 100);
        COMPROBAR(c->estado() == CelularUsb::Listo);
        return 0;
    }
    int64_t cuadro = 0, ns = 0;
    COMPROBAR(c->momento(&cuadro, &ns) && cuadro >= cursor && cuadro > desde);
    const double ms = double(ya() - ns) / 1e6;
    std::printf("  el último cuadro entró hace %.1f ms\n", ms);
    COMPROBAR(ms > 40 && ms < 90);
    return 0;
}
