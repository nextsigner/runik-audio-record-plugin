#include "ritmo.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "signalsmith-stretch.h"

std::shared_ptr<Sonido> cambiarRitmo(const Sonido &s, int ritmo, const std::atomic<bool> &cancelar)
{
    const int c = s.canales;
    const int64_t n = s.cuadros();
    const double f = factorRitmo(std::clamp(ritmo, -kRitmoMaximo, kRitmoMaximo));
    const int64_t total = std::llround(double(n) / f);

    signalsmith::stretch::SignalsmithStretch<float> motor(1L);   // semilla fija: siempre sale igual
    motor.presetDefault(c, float(Sonido::kFrecuencia));
    // Lo que sale al principio es anterior al comienzo del audio: se descarta, y así no se corre
    const int64_t antes = std::llround(motor.outputLatency() + motor.inputLatency() / f);

    auto r = std::make_shared<Sonido>();
    r->canales = c;
    r->datos.resize(size_t(total * c));
    constexpr int kParte = 4800;
    std::vector<std::vector<float>> entra(static_cast<size_t>(c)), sale(static_cast<size_t>(c), std::vector<float>(kParte));
    int64_t leido = 0;
    for (int64_t o = 0; o < antes + total; o += kParte) {
        if (cancelar.load())
            return nullptr;
        // Desde el comienzo y no sumando de a partes, para que el redondeo no se acumule
        const int64_t hasta = std::llround(double(o + kParte) * f);
        const int cuantos = int(hasta - leido);
        for (int k = 0; k < c; ++k) {
            std::vector<float> &e = entra[size_t(k)];
            e.assign(size_t(cuantos), 0.0f);                     // después del final, silencio
            for (int64_t i = 0; i < std::min<int64_t>(cuantos, n - leido); ++i)
                e[size_t(i)] = s.datos[size_t((leido + i) * c + k)] / 32768.0f;
        }
        leido = hasta;
        motor.process(entra, cuantos, sale, kParte);
        for (int i = 0; i < kParte; ++i) {
            const int64_t d = o + i - antes;
            if (d < 0 || d >= total)
                continue;
            for (int k = 0; k < c; ++k) {
                float v = sale[size_t(k)][size_t(i)];
                const float a = std::fabs(v);
                if (a > 0.9f)             // se redondea en vez de recortarse, como el mezclador
                    v = std::copysign(0.9f + 0.1f * std::tanh((a - 0.9f) / 0.1f), v);
                r->datos[size_t(d * c + k)] = int16_t(std::lround(v * 32767.0f));
            }
        }
    }
    r->calcularPicos();
    return r;
}
