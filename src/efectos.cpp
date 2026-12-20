#include "efectos.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kFs = Sonido::kFrecuencia;

// ---------- Filtros (fórmulas de R. Bristow-Johnson) ----------
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    float operator()(float x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return float(y);
    }
    void poner(double c0, double c1, double c2, double d0, double d1, double d2)
    {
        b0 = c0 / d0; b1 = c1 / d0; b2 = c2 / d0; a1 = d1 / d0; a2 = d2 / d0;
    }
    static Biquad pasaAltos(double f, double q)
    {
        Biquad b;
        const double w = 2 * kPi * f / kFs, c = std::cos(w), al = std::sin(w) / (2 * q);
        b.poner((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        return b;
    }
    static Biquad campana(double f, double q, double db)
    {
        Biquad b;
        const double A = std::pow(10, db / 40), w = 2 * kPi * f / kFs, c = std::cos(w), al = std::sin(w) / (2 * q);
        b.poner(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        return b;
    }
    static Biquad agudos(double f, double db)       // estante de agudos, pendiente 1
    {
        Biquad b;
        const double A = std::pow(10, db / 40), w = 2 * kPi * f / kFs, c = std::cos(w);
        const double al = std::sin(w) / 2 * std::sqrt(2.0), r = 2 * std::sqrt(A) * al;
        b.poner(A * ((A + 1) + (A - 1) * c + r), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - r),
                (A + 1) - (A - 1) * c + r, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - r);
        return b;
    }
};

void ecualizar(std::vector<float> &x, int nivel)
{
    const double k = nivel;
    Biquad f[4] = {
        Biquad::pasaAltos(60 + 15 * k, 0.707),     // ruidos graves, golpes al micrófono
        Biquad::campana(300, 1.0, -0.8 * k),       // lo que embarra la voz
        Biquad::campana(3000, 0.9, 1.0 * k),       // presencia: que se entienda
        Biquad::agudos(10000, 0.8 * k),            // aire
    };
    for (float &v : x)
        for (Biquad &b : f)
            v = b(v);
}

// ---------- Compresor ----------
void comprimir(std::vector<float> &x, int nivel)
{
    const double umbral = -10 - 3.0 * nivel;               // dB
    const double razon = 1.5 + 0.9 * nivel;
    const double rodilla = 6;
    const double compensa = -umbral * (1 - 1 / razon) * 0.4;   // lo que se sube después
    const double ataque = std::exp(-1 / (0.005 * kFs)), suelta = std::exp(-1 / (0.12 * kFs));
    double env = 0;
    for (float &v : x) {
        const double a = std::fabs(v);
        env = a > env ? ataque * env + (1 - ataque) * a : suelta * env + (1 - suelta) * a;
        const double db = 20 * std::log10(std::max(env, 1e-6));
        double sobra = db - umbral, baja = 0;
        if (2 * sobra > rodilla)
            baja = sobra * (1 - 1 / razon);
        else if (2 * sobra > -rodilla)
            baja = (1 - 1 / razon) * (sobra + rodilla / 2) * (sobra + rodilla / 2) / (2 * rodilla);
        v = float(v * std::pow(10, (compensa - baja) / 20));
    }
}

// ---------- Reverberación (Freeverb, de Jezar at Dreampoint, dominio público) ----------
struct Peine
{
    std::vector<float> b; size_t i = 0; float guardado = 0, realim = 0, amort = 0;
    explicit Peine(size_t n) : b(n, 0) {}
    float operator()(float x)
    {
        const float y = b[i];
        guardado = y * (1 - amort) + guardado * amort;
        b[i] = x + guardado * realim;
        if (++i == b.size()) i = 0;
        return y;
    }
};
struct Paso
{
    std::vector<float> b; size_t i = 0;
    explicit Paso(size_t n) : b(n, 0) {}
    float operator()(float x)
    {
        const float d = b[i];
        b[i] = x + d * 0.5f;
        if (++i == b.size()) i = 0;
        return d - x;
    }
};

void reverberar(const std::vector<float> &x, std::vector<float> &L, std::vector<float> &R, int nivel,
                const std::atomic<bool> &cancelar)
{
    static const float sala[5] = {0.45f, 0.60f, 0.72f, 0.82f, 0.90f};
    static const float amortigua[5] = {0.60f, 0.50f, 0.45f, 0.40f, 0.30f};
    static const float mojado[5] = {0.06f, 0.10f, 0.15f, 0.21f, 0.28f};
    static const int antes[5] = {5, 12, 20, 30, 40};      // ms antes de que empiece
    const int n = std::clamp(nivel, 1, 5) - 1;
    static const int peines[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int pasos[4] = {556, 441, 341, 225};
    const double esc = kFs / 44100.0;
    std::vector<Peine> pl, pr;
    std::vector<Paso> al, ar;
    for (int c : peines) {
        pl.emplace_back(size_t(c * esc)); pr.emplace_back(size_t((c + 23) * esc));
    }
    for (int c : pasos) {
        al.emplace_back(size_t(c * esc)); ar.emplace_back(size_t((c + 23) * esc));
    }
    for (std::vector<Peine> *p : {&pl, &pr})
        for (Peine &c : *p) { c.realim = sala[n] * 0.28f + 0.7f; c.amort = amortigua[n] * 0.4f; }
    const size_t retraso = size_t(antes[n] * kFs / 1000);
    const float mo = mojado[n] * 3;
    L.assign(x.size(), 0);
    R.assign(x.size(), 0);
    for (size_t i = 0; i < x.size(); ++i) {
        if ((i & 0xffff) == 0 && cancelar.load())
            return;
        const float in = (i >= retraso ? x[i - retraso] : 0.0f) * 0.015f * 2;
        float l = 0, r = 0;
        for (size_t k = 0; k < 8; ++k) { l += pl[k](in); r += pr[k](in); }
        for (size_t k = 0; k < 4; ++k) { l = al[k](l); r = ar[k](r); }
        L[i] = x[i] + l * mo;
        R[i] = x[i] + r * mo;
    }
}

inline int16_t aEntero(float v)
{
    const float a = std::fabs(v);
    if (a > 0.9f)                 // se redondea en vez de recortarse, como el mezclador
        v = std::copysign(0.9f + 0.1f * std::tanh((a - 0.9f) / 0.1f), v);
    return int16_t(std::lround(v * 32767.0f));
}

} // namespace

std::shared_ptr<Sonido> aplicarEfectos(const Sonido &s, const Efectos &e, const std::atomic<bool> &cancelar)
{
    const int c = s.canales;
    const int64_t n = s.cuadros();
    static const double cola[6] = {0, 0.8, 1.4, 2.0, 2.8, 3.6};   // segundos que sigue sonando la reverberación
    const int64_t total = n + (e.reverb > 0 ? int64_t(cola[std::clamp(e.reverb, 0, 5)] * kFs) : 0);

    // Se trabaja en mono: una voz grabada lo es
    std::vector<float> x(size_t(total), 0);
    for (int64_t i = 0; i < n; ++i) {
        float v = 0;
        for (int k = 0; k < c; ++k)
            v += s.datos[size_t(i * c + k)];
        x[size_t(i)] = v / (32768.0f * c);
    }
    if (e.eq > 0)
        ecualizar(x, std::min(e.eq, 5));
    if (cancelar.load())
        return nullptr;
    if (e.comp > 0)
        comprimir(x, std::min(e.comp, 5));
    if (cancelar.load())
        return nullptr;

    auto r = std::make_shared<Sonido>();
    if (e.reverb > 0) {
        std::vector<float> L, R;
        reverberar(x, L, R, e.reverb, cancelar);
        if (cancelar.load())
            return nullptr;
        r->canales = 2;
        r->datos.resize(size_t(total) * 2);
        for (size_t i = 0; i < size_t(total); ++i) {
            r->datos[i * 2] = aEntero(L[i]);
            r->datos[i * 2 + 1] = aEntero(R[i]);
        }
    } else {
        r->canales = 1;
        r->datos.resize(size_t(total));
        for (size_t i = 0; i < size_t(total); ++i)
            r->datos[i] = aEntero(x[i]);
    }
    r->calcularPicos();
    return r;
}
