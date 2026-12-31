// La reserva del monitor contra un micrófono que entrega de a tandas irregulares. Compara con leer sin reserva
#include "../../src/colchon.h"
#include <cstdio>
#include <random>
#include <vector>
struct Caso { const char *nombre; int tanda; double tarda, reloj; double traba; int inicial; };
int main()
{
    const Caso casos[] = {{"USB parejo", 1024, 0.002, 1, 0, 1920}, {"USB irregular", 1024, 0.015, 1, 0, 1920},
                          {"reloj rapido", 1024, 0.010, 1.0004, 0, 1920}, {"reloj lento", 1024, 0.010, 0.9996, 0, 1920},
                          {"con trabas", 1024, 0.010, 1, 0.08, 1920}, {"tandas de 85 ms", 4096, 0.010, 1, 0, 1920},
                          {"tandas de 120ms", 5760, 0.010, 1.0002, 0, 1920}, {"placa de la PC", 240, 0.001, 1, 0, 240}};
    int mal = 0;
    for (const Caso &c : casos) {
        for (int nuevo = 0; nuevo < 2; ++nuevo) {
            std::mt19937 azar(7);
            std::uniform_real_distribution<double> u(0, 1);
            const size_t T = 1 << 14, P = 480;
            std::vector<int16_t> anillo(T);
            Colchon col;
            col.reiniciar(c.inicial);
            size_t w = 0, r = 0;
            double llega = 0, ultima = 0;
            int huecos = 0, tarde = 0;
            double suma = 0, tope = 0;
            const int vueltas = 60 * 100;
            for (int v = 0; v < vueltas; ++v) {
                const double t = v * double(P) / 48000;
                while (llega <= t) {
                    for (int i = 0; i < c.tanda; ++i, ++w)
                        anillo[w % T] = 10000;             // continua: un hueco es una muestra en cero
                    const double base = double(w + size_t(c.tanda)) / 48000 / c.reloj;
                    llega = std::max(ultima, base + u(azar) * c.tarda + (c.traba > 0 && u(azar) < 0.003 ? c.traba : 0));
                    ultima = llega;
                }
                std::vector<float> s(P * 2, 0.0f);
                if (nuevo) {
                    r = col.sumar(s.data(), int(P), anillo.data(), T, r, w, 1 / 32768.0f);
                } else {
                    if (w - r > 4800) r = w - 960;
                    for (size_t k = 0; k < P && r != w; ++k, ++r) s[k * 2] = s[k * 2 + 1] = anillo[r % T] / 32768.0f;
                }
                if (v < 100) continue;
                bool h = false;
                for (size_t k = 0; k < P; ++k) h = h || s[k * 2] < 0.15f;
                huecos += h;
                if (v > vueltas / 2) tarde += h;
                suma += double(w - r) / 48; tope = std::max(tope, double(w - r) / 48);
            }
            std::printf("%-15s %-6s huecos en 1 min: %4d (segunda mitad %4d)  reserva media %3.0f ms, maxima %3.0f ms\n", c.nombre,
                        nuevo ? "nuevo" : "viejo", huecos, tarde, suma / (vueltas - 100), tope);
            if (nuevo && tarde > (c.traba > 0 ? 15 : 0)) ++mal;
        }
    }
    std::puts(mal ? "MAL" : "Reserva del monitor: bien");
    return mal;
}
