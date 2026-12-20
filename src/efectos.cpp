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
    static Biquad pasaBajos(double f, double q)
    {
        Biquad b;
        const double w = 2 * kPi * f / kFs, c = std::cos(w), al = std::sin(w) / (2 * q);
        b.poner((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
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

inline double aDb(double v) { return 20 * std::log10(std::max(v, 1e-7)); }
inline double deDb(double d) { return std::pow(10, d / 20); }

// ---------- Puerta de ruido ----------
void puertaDeRuido(std::vector<float> &x, int nivel)
{
    static const double umbral[5] = {-60, -54, -48, -43, -38};    // dBFS
    static const double cuanto[5] = {10, 15, 20, 30, 40};         // dB que baja lo que queda debajo
    const int n = nivel - 1;
    const double sigue = std::exp(-1 / (0.002 * kFs)), suelta = std::exp(-1 / (0.15 * kFs));
    const double abre = std::exp(-1 / (0.003 * kFs)), cierra = std::exp(-1 / (0.08 * kFs));
    const double piso = deDb(-cuanto[n]), u = deDb(umbral[n]);
    const int64_t espera = int64_t(0.12 * kFs);        // tras la última palabra, sigue abierta un momento
    double env = 0, g = 1;
    int64_t abierta = 0;
    for (float &v : x) {
        const double a = std::fabs(v);
        env = a > env ? sigue * env + (1 - sigue) * a : suelta * env + (1 - suelta) * a;
        if (env > u)
            abierta = espera;
        else if (abierta > 0)
            --abierta;
        const double meta = abierta > 0 ? 1.0 : piso;
        g = meta > g ? abre * g + (1 - abre) * meta : cierra * g + (1 - cierra) * meta;
        v = float(v * g);
    }
}

// ---------- Quita eses ----------
void quitarEses(std::vector<float> &x, int nivel)
{
    static const double umbral[5] = {-20, -24, -28, -32, -36};
    static const double maximo[5] = {4, 6, 8, 10, 12};
    const int n = nivel - 1;
    Biquad h1 = Biquad::pasaAltos(4500, 0.707), h2 = Biquad::pasaAltos(4500, 0.707);
    const double sigue = std::exp(-1 / (0.0005 * kFs)), suelta = std::exp(-1 / (0.06 * kFs));
    double env = 0;
    for (float &v : x) {
        const float h = h2(h1(v));
        const double a = std::fabs(h);
        env = a > env ? sigue * env + (1 - sigue) * a : suelta * env + (1 - suelta) * a;
        const double baja = std::min(maximo[n], std::max(0.0, (aDb(env) - umbral[n]) * 0.7));
        v = float(v + h * (deDb(-baja) - 1));
    }
}

// ---------- Afinación ----------
// Busca la nota de cada momento (YIN, a 12 kHz) y la corre a la más cercana de las 12 con
// TD-PSOLA: pedacitos de un período que se vuelven a pegar más juntos o más separados.
std::vector<float> buscarNotas(const std::vector<float> &x, int64_t n, int salto, const std::atomic<bool> &cancelar)
{
    // A 12 kHz alcanza para la voz y es 4 veces más rápido
    Biquad l1 = Biquad::pasaBajos(2500, 0.707), l2 = Biquad::pasaBajos(2500, 0.707);
    std::vector<float> y(size_t(n / 4 + 1));
    for (int64_t i = 0; i < n; ++i) {
        const float v = l2(l1(x[size_t(i)]));
        if (i % 4 == 0)
            y[size_t(i / 4)] = v;
    }
    const int W = 480, maxTau = 12000 / 70, minTau = 12000 / 1000, h = salto / 4;
    const int64_t m = int64_t(y.size());
    std::vector<float> f(size_t(n / salto + 1), 0);
    std::vector<double> d(size_t(maxTau + 1));
    for (size_t k = 0; k < f.size(); ++k) {
        if ((k & 255) == 0 && cancelar.load())
            return {};
        const int64_t s0 = int64_t(k) * h - W / 2;
        if (s0 < 0 || s0 + W + maxTau >= m)
            continue;
        const float *a = y.data() + s0;
        double e = 0;
        for (int j = 0; j < W; ++j)
            e += double(a[j]) * a[j];
        if (aDb(std::sqrt(e / W)) < -45)               // muy bajo: silencio o respiración
            continue;
        double suma = 0;
        d[0] = 1;
        for (int tau = 1; tau <= maxTau; ++tau) {
            double q = 0;
            for (int j = 0; j < W; ++j) {
                const double r = a[j] - a[j + tau];
                q += r * r;
            }
            suma += q;
            d[size_t(tau)] = suma > 0 ? q * tau / suma : 1;
        }
        int t = -1;
        for (int tau = minTau; tau < maxTau; ++tau) {
            if (d[size_t(tau)] < 0.15) {
                while (tau + 1 < maxTau && d[size_t(tau + 1)] < d[size_t(tau)])
                    ++tau;
                t = tau;
                break;
            }
        }
        if (t < 0)
            continue;                                   // sin nota clara: consonante, ruido
        const double a1 = d[size_t(t - 1)], a2 = d[size_t(t)], a3 = d[size_t(t + 1)];
        const double den = a1 - 2 * a2 + a3;
        const double fino = t + (std::fabs(den) > 1e-12 ? 0.5 * (a1 - a3) / den : 0);
        f[k] = float(12000.0 / fino);
    }
    // Saca saltos sueltos (mediana de 5)
    std::vector<float> g = f;
    for (size_t k = 2; k + 2 < f.size(); ++k) {
        if (f[k] <= 0)
            continue;
        float v[5];
        int c = 0;
        for (size_t j = k - 2; j <= k + 2; ++j)
            if (f[j] > 0)
                v[c++] = f[j];
        std::sort(v, v + c);
        g[k] = v[c / 2];
    }
    return g;
}

void afinar(std::vector<float> &x, int64_t n, int nivel, const std::atomic<bool> &cancelar)
{
    static const double fuerza[5] = {0.5, 0.7, 0.85, 1.0, 1.0};
    static const double demora[5] = {0.25, 0.15, 0.08, 0.03, 0.0};     // s hasta llegar a la nota
    const int lv = nivel - 1;
    const int salto = 480;                                             // 10 ms
    const std::vector<float> f = buscarNotas(x, n, salto, cancelar);
    if (f.empty())
        return;
    // Cuántos semitonos se corre cada momento
    std::vector<float> corre(f.size(), 0);
    const double a = demora[lv] > 0 ? 1 - std::exp(-0.01 / demora[lv]) : 1.0;
    double hecho = 0, nota = -100;
    for (size_t k = 0; k < f.size(); ++k) {
        double quiere = 0, paso = 0.5;
        if (f[k] > 0) {
            const double midi = 69 + 12 * std::log2(f[k] / 440.0);
            if (std::fabs(midi - nota) > 0.6)          // un poco de margen: que no tiemble entre dos notas
                nota = std::round(midi);
            quiere = (nota - midi) * fuerza[lv];
            paso = a;
        }
        hecho += paso * (quiere - hecho);
        corre[k] = float(hecho);
    }
    auto periodo = [&](double i) {                        // en muestras de 48 kHz
        const size_t k = std::min(f.size() - 1, size_t(i / salto));
        return f[k] > 0 ? kFs / f[k] : 240.0;            // sin nota: pedacitos de 5 ms, sin correr
    };
    auto razon = [&](double i) {
        const size_t k = std::min(corre.size() - 1, size_t(i / salto));
        return f[k] > 0 ? std::pow(2.0, corre[k] / 12.0) : 1.0;
    };
    // Marcas de análisis, una por período
    std::vector<double> marcas;
    for (double i = 0; i < double(n); i += periodo(i))
        marcas.push_back(i);
    std::vector<float> sal(x.size(), 0), peso(x.size(), 0);
    size_t k = 0;
    for (double ts = 0; ts < double(n);) {
        if ((int64_t(ts) & 0xffff) < 300 && cancelar.load())
            return;
        while (k + 1 < marcas.size() && std::fabs(marcas[k + 1] - ts) < std::fabs(marcas[k] - ts))
            ++k;
        const double T = periodo(marcas[k]);
        const int L = int(T);
        const int64_t c = int64_t(marcas[k]), dst = int64_t(ts);
        for (int j = -L; j <= L; ++j) {
            const int64_t o = c + j, q = dst + j;
            if (o < 0 || o >= n || q < 0 || q >= int64_t(x.size()))
                continue;
            const float w = float(0.5 + 0.5 * std::cos(kPi * j / (L + 1)));
            sal[size_t(q)] += x[size_t(o)] * w;
            peso[size_t(q)] += w;
        }
        ts += T / razon(ts);
    }
    for (size_t i = 0; i < size_t(n); ++i)
        x[i] = sal[i] / std::max(peso[i], 0.3f);
}

// ---------- Doblar la voz ----------
// Dos copias (una a cada lado) un poco atrasadas y con la altura apenas movida, como cantadas otra vez.
void doblar(const std::vector<float> &x, std::vector<float> &L, std::vector<float> &R, int nivel)
{
    static const float mezcla[5] = {0.15f, 0.25f, 0.35f, 0.45f, 0.55f};
    static const double hondo[5] = {0.5, 0.8, 1.2, 1.6, 2.0};          // ms de vaivén
    const int n = nivel - 1;
    const double baseL = 0.015 * kFs, baseR = 0.022 * kFs, h = hondo[n] / 1000 * kFs;
    L = x;
    R = x;
    auto leer = [&](double i) {
        if (i < 0) return 0.0f;
        const size_t a = size_t(i);
        if (a + 1 >= x.size()) return 0.0f;
        const float fr = float(i - double(a));
        return x[a] * (1 - fr) + x[a + 1] * fr;
    };
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = double(i) / kFs;
        const double dl = baseL + h * std::sin(2 * kPi * 0.31 * t);
        const double dr = baseR + h * std::sin(2 * kPi * 0.43 * t + 1.7);
        L[i] += mezcla[n] * leer(double(i) - dl);
        R[i] += mezcla[n] * leer(double(i) - dr);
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

// L y R entran secos y salen con la reverberación sumada
void reverberar(std::vector<float> &L, std::vector<float> &R, int nivel,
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
    const std::vector<float> sl = L, sr = R;            // lo seco, para la entrada atrasada
    for (size_t i = 0; i < L.size(); ++i) {
        if ((i & 0xffff) == 0 && cancelar.load())
            return;
        const float in = (i >= retraso ? sl[i - retraso] + sr[i - retraso] : 0.0f) * 0.015f;
        float l = 0, r = 0;
        for (size_t k = 0; k < 8; ++k) { l += pl[k](in); r += pr[k](in); }
        for (size_t k = 0; k < 4; ++k) { l = al[k](l); r = ar[k](r); }
        L[i] += l * mo;
        R[i] += r * mo;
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
    const int64_t total = n + (e.reverb > 0 ? int64_t(cola[std::clamp(e.reverb, 0, 5)] * kFs) : 0)
                          + (e.doble > 0 ? int64_t(0.03 * kFs) : 0);

    // Se trabaja en mono: una voz grabada lo es
    std::vector<float> x(size_t(total), 0);
    for (int64_t i = 0; i < n; ++i) {
        float v = 0;
        for (int k = 0; k < c; ++k)
            v += s.datos[size_t(i * c + k)];
        x[size_t(i)] = v / (32768.0f * c);
    }
    // El orden habitual para una voz
    if (e.puerta > 0)
        puertaDeRuido(x, std::min(e.puerta, 5));
    if (e.afinacion > 0)
        afinar(x, n, std::min(e.afinacion, 5), cancelar);
    if (cancelar.load())
        return nullptr;
    if (e.eq > 0)
        ecualizar(x, std::min(e.eq, 5));
    if (e.eses > 0)
        quitarEses(x, std::min(e.eses, 5));
    if (e.comp > 0)
        comprimir(x, std::min(e.comp, 5));
    if (cancelar.load())
        return nullptr;

    auto r = std::make_shared<Sonido>();
    if (e.reverb > 0 || e.doble > 0) {
        std::vector<float> L, R;
        if (e.doble > 0)
            doblar(x, L, R, std::min(e.doble, 5));
        else
            L = R = x;
        if (e.reverb > 0)
            reverberar(L, R, e.reverb, cancelar);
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
