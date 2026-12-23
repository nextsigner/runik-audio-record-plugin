#include "efectos.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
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
    static Biquad graves(double f, double db)       // estante de graves, pendiente 1
    {
        Biquad b;
        const double A = std::pow(10, db / 40), w = 2 * kPi * f / kFs, c = std::cos(w);
        const double al = std::sin(w) / 2 * std::sqrt(2.0), r = 2 * std::sqrt(A) * al;
        b.poner(A * ((A + 1) - (A - 1) * c + r), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - r),
                (A + 1) + (A - 1) * c + r, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - r);
        return b;
    }
};

// ---------- Limitador ----------
// Baja solo los picos que se pasan, 2 ms antes de que lleguen, y vuelve en 100 ms: con mucho
// volumen no distorsiona. R puede faltar (mono); con los dos, bajan juntos.
void limitar(std::vector<float> &L, std::vector<float> *R)
{
    const float techo = 0.89f;
    const float sube = float(1 / (0.002 * kFs)), vuelve = float(1 / (0.1 * kFs));
    const size_t n = L.size();
    std::vector<float> g(n, 1.0f);
    bool hace = false;
    for (size_t i = 0; i < n; ++i) {
        const float a = R ? std::max(std::fabs(L[i]), std::fabs((*R)[i])) : std::fabs(L[i]);
        if (a > techo) { g[i] = techo / a; hace = true; }
    }
    if (!hace)
        return;
    for (size_t i = n - 1; i-- > 0;)
        g[i] = std::min(g[i], g[i + 1] + sube);
    for (size_t i = 1; i < n; ++i)
        g[i] = std::min(g[i], g[i - 1] + vuelve);
    for (size_t i = 0; i < n; ++i) {
        L[i] *= g[i];
        if (R)
            (*R)[i] *= g[i];
    }
}

// Desde la 1.11.0 el nivel 3 es lo que antes era el 5
void ecualizar(std::vector<float> &x, int nivel)
{
    const double k = nivel * 5.0 / 3.0;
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

// Graves, medios y agudos por separado: cada nivel suma 3 dB (el 5, 15 dB)
void ecualizarBandas(std::vector<float> &x, int graves, int medios, int agudos)
{
    std::vector<Biquad> f;
    if (graves > 0) {
        f.push_back(Biquad::pasaAltos(50, 0.707));          // que no suba el retumbe
        f.push_back(Biquad::graves(220, 3.0 * graves));
    }
    if (medios > 0)
        f.push_back(Biquad::campana(1200, 0.7, 3.0 * medios));
    if (agudos > 0)
        f.push_back(Biquad::agudos(4500, 3.0 * agudos));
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

// ---------- Cancelación de ruido ----------
// Averigua cuánto ruido parejo (ventilador, soplido, zumbido) hay en cada frecuencia, mirando lo
// más bajo de toda la grabación, y lo baja también mientras se canta (Wiener, Ephraim-Malah).
struct Fft
{
    static constexpr int N = 2048;
    std::vector<std::complex<float>> giro;
    std::vector<int> inv;
    Fft() : giro(N / 2), inv(N)
    {
        for (int i = 0; i < N / 2; ++i)
            giro[size_t(i)] = std::polar(1.0f, float(-2 * kPi * i / N));
        for (int i = 1, j = 0; i < N; ++i) {
            int b = N >> 1;
            for (; j & b; b >>= 1)
                j ^= b;
            j ^= b;
            inv[size_t(i)] = j;
        }
    }
    void operator()(std::complex<float> *a, bool alReves) const
    {
        for (int i = 0; i < N; ++i)
            if (i < inv[size_t(i)])
                std::swap(a[i], a[inv[size_t(i)]]);
        for (int l = 2; l <= N; l <<= 1) {
            const int m = l / 2, p = N / l;
            for (int i = 0; i < N; i += l)
                for (int k = 0; k < m; ++k) {
                    const std::complex<float> w = giro[size_t(k * p)];
                    const float wi = alReves ? -w.imag() : w.imag();
                    const std::complex<float> b = a[i + k + m];
                    const std::complex<float> t(b.real() * w.real() - b.imag() * wi, b.real() * wi + b.imag() * w.real());
                    a[i + k + m] = a[i + k] - t;
                    a[i + k] += t;
                }
        }
    }
};

void cancelarRuido(std::vector<float> &x, int64_t n, int nivel, const std::atomic<bool> &cancelar)
{
    static const double maximo[5] = {8, 13, 18, 25, 34};           // dB que baja el ruido, como mucho
    static const double exceso[5] = {1.0, 1.3, 1.7, 2.2, 3.0};     // cuánto ruido se da por seguro
    constexpr int N = Fft::N, H = N / 4, B = N / 2 + 1;
    const int lv = nivel - 1;
    if (n < N)
        return;
    const Fft fft;
    std::vector<float> ven(N);
    for (int i = 0; i < N; ++i)
        ven[size_t(i)] = float(std::sin(kPi * (i + 0.5) / N));     // raíz de Hann, a la ida y a la vuelta
    std::vector<std::complex<float>> a(N);
    auto cargar = [&](int64_t s) {
        for (int i = 0; i < N; ++i) {
            const int64_t o = s + i;
            a[size_t(i)] = o >= 0 && o < n ? x[size_t(o)] * ven[size_t(i)] : 0.0f;
        }
        fft(a.data(), false);
    };

    // 1) El ruido: por frecuencia, un histograma en dB de la potencia suavizada
    constexpr int kDb = 180;
    std::vector<uint32_t> hist(size_t(B) * kDb, 0);
    std::vector<float> suave(B, 0);
    std::vector<double> energia;
    bool primero = true;
    uint32_t cuadros = 0;
    for (int64_t s = 0, k = 0; s + N <= n; s += H, ++k) {
        if ((k & 63) == 0 && cancelar.load())
            return;
        cargar(s);
        double e = 0;
        for (int b = 1; b < B; ++b)
            e += std::norm(a[size_t(b)]);
        if (e < 1e-6) {                        // silencio digital: no dice nada del ruido
            primero = true;
            continue;
        }
        energia.push_back(e);
        for (int b = 0; b < B; ++b) {
            const float q = std::norm(a[size_t(b)]);
            suave[size_t(b)] = primero ? q : 0.5f * suave[size_t(b)] + 0.5f * q;
            const int d = std::clamp(int(10 * std::log10(suave[size_t(b)] + 1e-14f) + 140), 0, kDb - 1);
            hist[size_t(b) * kDb + size_t(d)]++;
        }
        primero = false;
        ++cuadros;
    }
    if (cuadros < 4)
        return;
    std::vector<double> ruido(B);
    double total = 0;
    for (int b = 0; b < B; ++b) {
        uint32_t c = 0;
        int d = 0;
        while (d < kDb - 1 && (c += hist[size_t(b) * kDb + size_t(d)]) < cuadros / 10 + 1)
            ++d;
        ruido[size_t(b)] = std::pow(10, (d + 0.5 - 140) / 10) * 2;      // lo más bajo queda corto: se compensa
        if (b > 0)
            total += ruido[size_t(b)];
    }
    // Una nota sostenida sin pausas no es ruido: nunca más que 12 dB por debajo de lo fuerte
    const size_t alto = energia.size() * 9 / 10;
    std::nth_element(energia.begin(), energia.begin() + std::ptrdiff_t(alto), energia.end());
    const double tope = energia[alto] / 16;
    if (total > tope)
        for (double &r : ruido)
            r *= tope / total;
    for (double &r : ruido)
        r = std::max(r * exceso[lv], 1e-14);

    // 2) Se baja en cada frecuencia lo que no se despega del ruido
    const double piso = deDb(-maximo[lv]);
    std::vector<double> previo(B, 0);
    std::vector<float> gan(B), y(size_t(n), 0);
    for (int64_t s = -(N - H), k = 0; s < n; s += H, ++k) {
        if ((k & 63) == 0 && cancelar.load())
            return;
        cargar(s);
        for (int b = 0; b < B; ++b) {
            const double post = std::norm(a[size_t(b)]) / ruido[size_t(b)];
            const double xi = 0.96 * previo[size_t(b)] + 0.04 * std::max(post - 1, 0.0);
            // Si aparece de golpe algo muy por encima del ruido (el ataque de una sílaba), pasa enseguida
            const double x2 = post > 12 ? std::max(xi, 0.5 * (post - 1)) : xi;
            const double g = x2 / (1 + x2);
            previo[size_t(b)] = g * g * post;
            gan[size_t(b)] = float(std::max(g, piso));
        }
        for (int b = 0; b < B; ++b) {              // vecinas parecidas: sin campanitas
            const float i = gan[size_t(std::max(b - 1, 0))], c = gan[size_t(b)], d = gan[size_t(std::min(b + 1, B - 1))];
            const float g = std::max(c, 0.25f * i + 0.5f * c + 0.25f * d);   // nunca menos que la propia: no apaga la voz
            a[size_t(b)] *= g;
            if (b > 0 && b < N / 2)
                a[size_t(N - b)] = std::conj(a[size_t(b)]);
        }
        fft(a.data(), true);
        for (int i = 0; i < N; ++i) {
            const int64_t o = s + i;
            if (o >= 0 && o < n)
                y[size_t(o)] += a[size_t(i)].real() * ven[size_t(i)] * (0.5f / N);
        }
    }
    std::copy(y.begin(), y.end(), x.begin());
}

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

// Línea de retardo con lectura entre muestras
struct Retardo
{
    std::vector<float> b; size_t i = 0;
    explicit Retardo(double maximo) : b(size_t(maximo) + 4, 0) {}
    void meter(float v) { b[i] = v; if (++i == b.size()) i = 0; }
    float leer(double d) const          // d >= 1: 1 es lo último que entró
    {
        const size_t e = size_t(d);
        const float f = float(d - double(e));
        const size_t n = b.size(), p = (i + n - e) % n, q = (p + n - 1) % n;
        return b[p] * (1 - f) + b[q] * f;
    }
};

// ---------- Coros ----------
// De 2 a 6 voces más, repartidas a los costados, cada una con su atraso y su vaivén de altura.
void coros(std::vector<float> &L, std::vector<float> &R, int nivel, const std::atomic<bool> &cancelar)
{
    static const int voces[5] = {2, 4, 4, 6, 6};
    static const double mezcla[5] = {0.35, 0.45, 0.65, 0.8, 1.0};       // las voces juntas, contra la original
    static const double hondo[5] = {1.2, 1.6, 2.2, 2.8, 3.5};           // ms de vaivén
    static const double atraso[6] = {17, 23, 29, 35, 41, 47};           // ms
    static const double ritmo[6] = {0.61, 0.73, 0.47, 0.89, 0.37, 0.53};// Hz
    static const double lado[6] = {-0.9, 0.9, -0.5, 0.5, -1.0, 1.0};
    const int n = nivel - 1, c = voces[n];
    const double g = mezcla[n] * std::sqrt(2.0 / c), seco = 1 / std::sqrt(1 + 0.5 * mezcla[n] * mezcla[n]);
    Retardo d(0.06 * kFs);
    double gl[6], gr[6];
    for (int k = 0; k < c; ++k) {
        gl[k] = g * std::cos((lado[k] + 1) * kPi / 4);
        gr[k] = g * std::sin((lado[k] + 1) * kPi / 4);
    }
    for (size_t i = 0; i < L.size(); ++i) {
        if ((i & 0xffff) == 0 && cancelar.load())
            return;
        d.meter(0.5f * (L[i] + R[i]));
        const double t = double(i) / kFs;
        double l = L[i], r = R[i];
        for (int k = 0; k < c; ++k) {
            const double v = d.leer((atraso[k] + hondo[n] * std::sin(2 * kPi * ritmo[k] * t + 1.1 * k)) * kFs / 1000);
            l += gl[k] * v;
            r += gr[k] * v;
        }
        L[i] = float(l * seco);
        R[i] = float(r * seco);
    }
}

// ---------- Flanger ----------
// Una copia muy cerca (menos de 7 ms) que va y viene y se realimenta: el barrido "de avión".
void flanger(std::vector<float> &L, std::vector<float> &R, int nivel)
{
    static const double hondo[5] = {1.5, 2.5, 3.5, 4.5, 6.0};           // ms
    static const double realim[5] = {0.15, 0.30, 0.45, 0.60, 0.75};
    static const double mezcla[5] = {0.35, 0.50, 0.65, 0.80, 1.0};
    static const double ritmo[5] = {0.20, 0.22, 0.25, 0.28, 0.32};      // Hz
    const int n = nivel - 1;
    const double seco = 1 / (1 + 0.5 * mezcla[n]);
    int canal = 0;
    for (std::vector<float> *p : {&L, &R}) {
        Retardo d(0.01 * kFs);
        const double fase = canal++ * kPi / 2;                          // los lados, a destiempo
        for (size_t i = 0; i < p->size(); ++i) {
            const double t = double(i) / kFs;
            const double ms = 0.4 + hondo[n] * (0.5 - 0.5 * std::cos(2 * kPi * ritmo[n] * t + fase));
            const float v = d.leer(ms * kFs / 1000);
            const float x = (*p)[i];
            d.meter(float(x + realim[n] * v));
            (*p)[i] = float((x + mezcla[n] * v) * seco);
        }
    }
}

// ---------- Eco ----------
// Repeticiones que se van apagando y perdiendo brillo, alternando un lado y el otro.
constexpr double kEcoCada[5] = {0.14, 0.22, 0.30, 0.38, 0.48};          // s entre repeticiones
constexpr double kEcoSigue[5] = {0.20, 0.32, 0.44, 0.54, 0.64};         // cuánto queda en cada una
double colaEco(int nivel)                                               // s hasta bajar 50 dB
{
    const int n = nivel - 1;
    return kEcoCada[n] * (1 + std::ceil(-50 / (20 * std::log10(kEcoSigue[n]))));
}
void eco(std::vector<float> &L, std::vector<float> &R, int nivel)
{
    static const float mezcla[5] = {0.25f, 0.35f, 0.45f, 0.55f, 0.70f};
    const int n = nivel - 1;
    const size_t D = size_t(kEcoCada[n] * kFs);
    std::vector<float> a(D, 0), b(D, 0);
    Biquad brilloA = Biquad::pasaBajos(4500, 0.6), brilloB = Biquad::pasaBajos(4500, 0.6);
    Biquad gravesA = Biquad::pasaAltos(150, 0.6), gravesB = Biquad::pasaAltos(150, 0.6);
    const float s = float(kEcoSigue[n]);
    for (size_t i = 0, k = 0; i < L.size(); ++i) {
        const float ea = a[k], eb = b[k];
        a[k] = gravesA(brilloA(0.5f * (L[i] + R[i]) + s * eb));
        b[k] = gravesB(brilloB(s * ea));
        if (++k == D) k = 0;
        // Cada repetición de un lado se oye también, más baja, del otro
        L[i] += mezcla[n] * (ea + 0.35f * eb);
        R[i] += mezcla[n] * (0.35f * ea + eb);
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

// ---------- Ambiente ----------
// Cómo suena una voz en un lugar o a través de un aparato. Los lugares suman sus rebotes, con el
// color de sus paredes; los aparatos cambian la voz misma. El nivel es cuánto se nota.
constexpr double kColaLugar[8] = {0.9, 5.5, 3.0, 3.0, 0.0, 0.05, 0.9, 0.7};    // s que sigue sonando

double energia(const std::vector<float> &L, const std::vector<float> &R)
{
    double e = 0;
    for (size_t i = 0; i < L.size(); ++i)
        e += double(L[i]) * L[i] + double(R[i]) * R[i];
    return e;
}

// Ocho retardos que se realimentan mezclados entre sí: un recinto. Devuelve solo los rebotes.
struct Recinto
{
    double ms[8];           // largo de cada camino: el tamaño
    double dura;            // s hasta apagarse (60 dB)
    double brillo;          // Hz: arriba de esto se apaga antes
    double antes;           // ms hasta el primer rebote
};
void rebotes(const std::vector<float> &L, const std::vector<float> &R, const Recinto &c,
             std::vector<float> &wl, std::vector<float> &wr, const std::atomic<bool> &cancelar)
{
    std::vector<float> linea[8];
    size_t pos[8] = {};
    float g[8], lp[8] = {};
    for (int k = 0; k < 8; ++k) {
        linea[k].assign(size_t(c.ms[k] * kFs / 1000) | 1, 0.0f);
        g[k] = float(std::pow(10, -3 * c.ms[k] / 1000 / c.dura));
    }
    const float a = float(1 - std::exp(-2 * kPi * c.brillo / kFs));
    Paso p1(241), p2(601);
    const size_t espera = size_t(c.antes * kFs / 1000);
    wl.assign(L.size(), 0);
    wr.assign(L.size(), 0);
    for (size_t i = 0; i < L.size(); ++i) {
        if ((i & 0xffff) == 0 && cancelar.load())
            return;
        const float in = p2(p1(i >= espera ? 0.5f * (L[i - espera] + R[i - espera]) : 0.0f));
        float v[8];
        for (int k = 0; k < 8; ++k)
            v[k] = linea[k][pos[k]];
        wl[i] = v[0] - v[2] + v[4] - v[6];
        wr[i] = v[1] - v[3] + v[5] - v[7];
        for (int k = 0; k < 8; ++k) {
            lp[k] += a * (v[k] * g[k] - lp[k]);
            v[k] = lp[k];
        }
        for (int h = 1; h < 8; h <<= 1)             // Hadamard: todos con todos, sin perder ni ganar
            for (int k = 0; k < 8; ++k)
                if (!(k & h)) {
                    const float x = v[k], y = v[k | h];
                    v[k] = x + y;
                    v[k | h] = x - y;
                }
        for (int k = 0; k < 8; ++k) {
            linea[k][pos[k]] = v[k] * 0.35355339f + ((k & 2) ? -in : in);
            if (++pos[k] == linea[k].size()) pos[k] = 0;
        }
    }
}

void filtrar(std::vector<float> &x, std::vector<Biquad> f)
{
    for (float &v : x)
        for (Biquad &b : f)
            v = b(v);
}

// Suma los rebotes a "db" de la voz, medidos sobre todo el clip, y aleja la voz lo que diga "seco"
void sumarRebotes(std::vector<float> &L, std::vector<float> &R, const std::vector<float> &wl,
                  const std::vector<float> &wr, double db, double seco)
{
    const double ew = energia(wl, wr);
    const float m = ew > 1e-9 ? float(std::sqrt(energia(L, R) / ew) * deDb(db)) : 0.0f;
    for (size_t i = 0; i < L.size(); ++i) {
        L[i] = float(L[i] * seco) + wl[i] * m;
        R[i] = float(R[i] * seco) + wr[i] * m;
    }
}

void ambientar(std::vector<float> &L, std::vector<float> &R, int64_t voz, int lugar, int nivel,
               const std::atomic<bool> &cancelar)
{
    const int n = nivel - 1;
    std::vector<float> wl, wr;
    if (lugar <= 3) {                       // baño, catedral, estadio, túnel
        static const Recinto recintos[4] = {
            {{7.1, 8.3, 9.7, 11.3, 12.7, 14.9, 16.3, 18.1}, 0.8, 9000, 1},
            {{47, 53, 61, 71, 79, 89, 101, 113}, 5.5, 3800, 40},
            {{61, 71, 83, 97, 109, 127, 139, 151}, 2.4, 2600, 90},
            {{19, 23, 27, 31, 37, 41, 47, 53}, 3.0, 2800, 6},
        };
        static const double fuerte[5] = {-15, -11, -7, -3, 1};          // dB de los rebotes contra la voz
        static const double seco[5] = {1.0, 0.95, 0.88, 0.78, 0.65};
        rebotes(L, R, recintos[lugar], wl, wr, cancelar);
        if (cancelar.load())
            return;
        if (lugar == 2) {                   // los parlantes lejanos y la tribuna de enfrente
            static const double ms[4] = {170, 290, 430, 610};
            static const float g[4] = {1.0f, 0.8f, 0.6f, 0.4f};
            const double ew = energia(wl, wr);
            const float k = float(0.5 * std::sqrt(ew / std::max(energia(L, R), 1e-9)));
            for (int t = 0; t < 4; ++t) {
                const size_t d = size_t(ms[t] * kFs / 1000);
                for (size_t i = d; i < L.size(); ++i) {
                    const float v = 0.5f * (L[i - d] + R[i - d]) * g[t] * k * 2;
                    wl[i] += v * (t & 1 ? 0.4f : 1.0f);
                    wr[i] += v * (t & 1 ? 1.0f : 0.4f);
                }
            }
        }
        static const std::vector<Biquad> color[4] = {
            {Biquad::pasaAltos(180, 0.7), Biquad::campana(520, 2.0, 7), Biquad::campana(2800, 1.0, 4)},   // azulejos
            {Biquad::pasaAltos(110, 0.7)},
            {Biquad::pasaAltos(250, 0.7), Biquad::pasaBajos(3200, 0.7)},
            {Biquad::pasaAltos(90, 0.7), Biquad::campana(330, 1.6, 9), Biquad::campana(900, 2.0, 4)},     // tubo
        };
        filtrar(wl, color[lugar]);
        filtrar(wr, color[lugar]);
        sumarRebotes(L, R, wl, wr, fuerte[n], seco[n]);
        return;
    }

    const double antes = energia(L, R);
    if (lugar == 4 || lugar == 5) {         // teléfono, radio vieja: en mono
        const bool radio = lugar == 5;
        static const double pisoTel[5] = {150, 220, 300, 380, 480}, techoTel[5] = {6000, 4500, 3400, 2900, 2400};
        static const double pisoRad[5] = {120, 170, 230, 300, 380}, techoRad[5] = {6000, 5000, 4200, 3500, 2900};
        static const double empuje[5] = {1.2, 2, 3, 5, 8};
        static const double soplido[5] = {-62, -57, -52, -48, -44};
        const double lo = radio ? pisoRad[n] : pisoTel[n], hi = radio ? techoRad[n] : techoTel[n];
        for (size_t i = 0; i < L.size(); ++i)
            L[i] = 0.5f * (L[i] + R[i]);
        filtrar(L, {Biquad::pasaAltos(lo, 0.7), Biquad::pasaAltos(lo, 0.7), Biquad::pasaBajos(hi, 0.7),
                    Biquad::campana(radio ? 900 : 1700, 0.9, 1.5 * nivel)});
        double alto = 1e-6;
        for (float v : L)
            alto = std::max(alto, double(std::fabs(v)));
        const float e = float(empuje[n] / alto), s = float(alto / std::tanh(empuje[n]));
        for (float &v : L)
            v = std::tanh(v * e) * s;
        filtrar(L, {Biquad::pasaBajos(hi, 0.7), Biquad::pasaBajos(hi, 0.7)});
        if (radio) {
            Retardo d(0.01 * kFs);          // el tono apenas flota
            for (size_t i = 0; i < L.size(); ++i) {
                const double t = double(i) / kFs;
                d.meter(L[i]);
                L[i] = d.leer((3 + 0.3 * nivel * std::sin(2 * kPi * 0.55 * t) + 0.03 * nivel * std::sin(2 * kPi * 6.3 * t)) * kFs / 1000);
            }
        }
        const double hay = energia(L, L);
        const float k = hay > 1e-9 ? float(std::min(4.0, std::sqrt(antes / hay))) : 1.0f;
        for (float &v : L)
            v *= k;
        if (radio) {                        // soplido y chasquidos, solo mientras dura el clip
            uint32_t azar = 2463534242u;
            auto r = [&azar]() { azar ^= azar << 13; azar ^= azar >> 17; azar ^= azar << 5; return float(azar) / 4294967296.0f; };
            Biquad f1 = Biquad::pasaAltos(500, 0.7), f2 = Biquad::pasaBajos(hi, 0.7);
            const float g = float(deDb(soplido[n]) * 4);
            const int64_t borde = int64_t(0.05 * kFs);
            float chas = 0;
            for (int64_t i = 0; i < std::min(voz, int64_t(L.size())); ++i) {
                if (r() < 5.0f / float(kFs))
                    chas = (r() - 0.5f) * 40;
                const float orilla = std::min(1.0f, float(std::min(i, voz - i)) / float(borde));
                L[size_t(i)] += f2(f1(r() - 0.5f + chas)) * g * orilla;
                chas *= 0.93f;
            }
        }
        R = L;
        return;
    }

    // bajo el agua, otra habitación: se pierden los agudos y se suma un poco del lugar
    const bool agua = lugar == 6;
    static const double corteAgua[5] = {2400, 1600, 1050, 720, 500}, cortePared[5] = {3600, 2300, 1500, 1000, 680};
    const double f = agua ? corteAgua[n] : cortePared[n];
    int lado = 0;
    for (std::vector<float> *x : {&L, &R}) {
        filtrar(*x, {Biquad::pasaBajos(f, 0.7), Biquad::pasaBajos(f, 0.7), Biquad::pasaAltos(agua ? 50 : 90, 0.7),
                     agua ? Biquad::campana(f * 0.7, 1.5, 6) : Biquad::campana(240, 1.0, 4)});
        if (agua) {                         // el vaivén del agua
            Retardo d(0.03 * kFs);
            const double fase = 1.3 * lado++;
            for (size_t i = 0; i < x->size(); ++i) {
                const double t = double(i) / kFs;
                d.meter((*x)[i]);
                const double ms = 10 + 0.8 * nivel * std::sin(2 * kPi * 0.37 * t + fase) + 0.25 * nivel * std::sin(2 * kPi * 1.3 * t + 2 * fase);
                (*x)[i] = 0.6f * (*x)[i] + 0.6f * d.leer(ms * kFs / 1000);
            }
        }
    }
    static const Recinto deAgua = {{23, 29, 31, 37, 41, 47, 53, 59}, 0.9, 1500, 5};
    static const Recinto pieza = {{11, 13, 17, 19, 23, 27, 29, 31}, 0.6, 2500, 4};
    rebotes(L, R, agua ? deAgua : pieza, wl, wr, cancelar);
    if (cancelar.load())
        return;
    sumarRebotes(L, R, wl, wr, -12 + 2 * nivel, 1.0);
    const double hay = energia(L, R);       // no se pierde del todo el volumen
    const float k = hay > 1e-9 ? float(std::min(3.0, std::sqrt(antes / hay) * deDb(-0.6 * nivel))) : 1.0f;
    for (size_t i = 0; i < L.size(); ++i) {
        L[i] *= k;
        R[i] *= k;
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
                          + (e.doble > 0 ? int64_t(0.03 * kFs) : 0)
                          + (e.coros > 0 ? int64_t(0.06 * kFs) : 0)
                          + (e.flanger > 0 ? int64_t(0.05 * kFs) : 0)
                          + (e.eco > 0 ? int64_t(colaEco(std::min(e.eco, 5)) * kFs) : 0)
                          + (e.ambiente > 0 ? int64_t(kColaLugar[std::clamp(e.lugar, 0, 7)] * kFs) : 0);

    // Se trabaja en mono: una voz grabada lo es
    std::vector<float> x(size_t(total), 0);
    for (int64_t i = 0; i < n; ++i) {
        float v = 0;
        for (int k = 0; k < c; ++k)
            v += s.datos[size_t(i * c + k)];
        x[size_t(i)] = v / (32768.0f * c);
    }
    // El orden habitual para una voz
    if (e.ruido > 0)
        cancelarRuido(x, n, std::min(e.ruido, 5), cancelar);
    if (cancelar.load())
        return nullptr;
    if (e.puerta > 0)
        puertaDeRuido(x, std::min(e.puerta, 5));
    if (e.afinacion > 0)
        afinar(x, n, std::min(e.afinacion, 5), cancelar);
    if (cancelar.load())
        return nullptr;
    if (e.eq > 0)
        ecualizar(x, std::min(e.eq, 5));
    if (e.graves > 0 || e.medios > 0 || e.agudos > 0)
        ecualizarBandas(x, std::min(e.graves, 5), std::min(e.medios, 5), std::min(e.agudos, 5));
    if (e.eq > 3 || e.graves > 0 || e.medios > 0 || e.agudos > 0)
        limitar(x, nullptr);
    if (e.eses > 0)
        quitarEses(x, std::min(e.eses, 5));
    if (e.comp > 0)
        comprimir(x, std::min(e.comp, 5));
    if (cancelar.load())
        return nullptr;

    auto r = std::make_shared<Sonido>();
    if (e.reverb > 0 || e.doble > 0 || e.coros > 0 || e.flanger > 0 || e.eco > 0 || e.ambiente > 0) {
        std::vector<float> L, R;
        if (e.doble > 0)
            doblar(x, L, R, std::min(e.doble, 5));
        else
            L = R = x;
        if (e.coros > 0)
            coros(L, R, std::min(e.coros, 5), cancelar);
        if (e.flanger > 0)
            flanger(L, R, std::min(e.flanger, 5));
        if (e.eco > 0)
            eco(L, R, std::min(e.eco, 5));
        if (e.reverb > 0)
            reverberar(L, R, e.reverb, cancelar);
        if (e.ambiente > 0)
            ambientar(L, R, n, std::clamp(e.lugar, 0, 7), std::min(e.ambiente, 5), cancelar);
        if (e.coros > 0 || e.flanger > 0 || e.eco > 0 || e.ambiente > 0)
            limitar(L, &R);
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
