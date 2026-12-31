#include "mezclador.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

// ---------- Escena ----------

int64_t Escena::fin() const
{
    int64_t f = 0;
    for (const Pista &p : pistas) {
        if (p.sonido)
            f = std::max(f, p.inicio + p.hasta());
    }
    return f;
}

static constexpr int64_t kFundido = Sonido::kFrecuencia / 200;

void Escena::mezclar(int64_t desde, float *salida, int cuadros) const
{
    std::fill(salida, salida + cuadros * 2, 0.0f);
    for (const Pista &p : pistas) {
        if (p.callada || !p.sonido)
            continue;
        const int64_t pd = p.desde(), ph = p.hasta();
        const int64_t a = std::max(desde, p.inicio + pd);
        const int64_t b = std::min(desde + cuadros, p.inicio + ph);
        if (a >= b)
            continue;
        const float g = p.volumen / 32768.0f;
        float *s = salida + (a - desde) * 2;
        const int c = p.sonido->canales;
        const int16_t *d = p.sonido->datos.data() + (a - p.inicio) * c;
        for (int64_t i = a; i < b; ++i, s += 2, d += c) {
            float v = g;
            // En los cortes, 5 ms de fundido para que no haga un clic
            const int64_t k = i - p.inicio;
            if (pd > 0 && k - pd < kFundido)
                v *= float(k - pd) / kFundido;
            if (ph < p.sonido->cuadros() && ph - 1 - k < kFundido)
                v *= float(ph - 1 - k) / kFundido;
            s[0] += d[0] * v;
            s[1] += d[c - 1] * v;
        }
    }
    // Muchas pistas juntas pueden pasarse del máximo: se redondean en vez de recortarse
    for (int i = 0; i < cuadros * 2; ++i) {
        const float a = std::fabs(salida[i]);
        if (a > 0.9f)
            salida[i] = std::copysign(0.9f + 0.1f * std::tanh((a - 0.9f) / 0.1f), salida[i]);
    }
}

// ---------- Mezclador ----------

Mezclador::Mezclador()
{
    m_nueva = m_escena = std::make_shared<const Escena>();
}

void Mezclador::ponerEscena(std::shared_ptr<const Escena> escena)
{
    // Las que ya no usa nadie más se borran acá
    m_viejas.erase(std::remove_if(m_viejas.begin(), m_viejas.end(),
                                  [](const std::shared_ptr<const Escena> &e) { return e.use_count() == 1; }),
                   m_viejas.end());
    m_viejas.push_back(escena);
    std::lock_guard<std::mutex> l(m_candado);
    m_nueva = std::move(escena);
}

void Mezclador::generar(float *salida, int cuadros)
{
    if (m_candado.try_lock()) {
        if (m_escena != m_nueva)
            m_escena = m_nueva;       // la anterior sigue en m_viejas: no se libera en este hilo
        m_candado.unlock();
    }
    if (m_soloMonitor.load()) {
        std::fill(salida, salida + cuadros * 2, 0.0f);
    } else {
        const int64_t i = m_ir.exchange(-1);
        if (i >= 0) {
            m_posicion.store(i);
            m_alFin.store(false);
        }
        const int64_t pos = m_posicion.load();
        if (!m_sinFin.load() && pos >= m_escena->fin()) {
            std::fill(salida, salida + cuadros * 2, 0.0f);
            m_alFin.store(true);
        } else {
            m_escena->mezclar(pos, salida, cuadros);
            m_posicion.store(pos + cuadros);
        }
    }
    // El micrófono, si se está monitoreando
    size_t r = m_leido.load(), w = m_escrito.load(std::memory_order_acquire);
    if (!m_monitor.load()) {
        m_leido.store(w);
        m_colchon.reiniciar(reservaMonitor());
        return;
    }
    const int inicial = m_colchonInicial.exchange(-1);
    if (inicial >= 0) {
        m_colchon.reiniciar(inicial);
        r = w;                        // lo que quedó de la vez anterior no se oye
    }
    m_leido.store(m_colchon.sumar(salida, cuadros, m_anillo.data(), kAnillo, r, w, m_volMonitor.load() / 32768.0f));
}

Mezclador::Toma Mezclador::sacarToma()
{
    Toma t;
    t.inicio = m_desde;
    int64_t primera = 0;       // posición, contada desde m_desde, de la primera muestra
    if (!m_medidas.empty()) {
        std::sort(m_medidas.begin(), m_medidas.end());
        primera = m_medidas[m_medidas.size() / 2];
        // Un retraso de más de 3 segundos no es creíble
        t.medida = std::llabs(primera) < 3 * Sonido::kFrecuencia;
        if (!t.medida)
            primera = 0;
    }
    primera -= m_ajuste;
    t.retraso = -primera;
    if (primera < 0)           // lo que entró antes de que se oyera la posición inicial
        m_toma.erase(m_toma.begin(), m_toma.begin() + std::min<int64_t>(-primera, int64_t(m_toma.size())));
    else if (primera > 0 && !m_toma.empty())
        m_toma.insert(m_toma.begin(), size_t(primera), 0);
    t.datos = std::move(m_toma);
    m_toma = {};
    m_medidas.clear();
    return t;
}

#ifdef __linux__   // Android, o Runik Linux con linux/aaudio
#include <aaudio/AAudio.h>
#include <time.h>

static AAudioStream *flujo(void *f) { return static_cast<AAudioStream *>(f); }

static aaudio_data_callback_result_t alPedir(AAudioStream *, void *yo, void *datos, int32_t cuadros)
{
    static_cast<Mezclador *>(yo)->generar(static_cast<float *>(datos), cuadros);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void alFallar(AAudioStream *, void *yo, aaudio_result_t)
{
    static_cast<Mezclador *>(yo)->avisarPerdida();
}

static void cerrar(void *&f)
{
    if (!f)
        return;
    AAudioStream_requestStop(flujo(f));
    AAudioStream_close(flujo(f));
    f = nullptr;
}

bool Mezclador::abrirSalida()
{
    if (abrirSalida(m_dispositivo))
        return true;
    // La elegida ya no está (ej. se desconectó el Bluetooth): por la normal
    return m_dispositivo != 0 && abrirSalida(0);
}

bool Mezclador::abrirSalida(int dispositivo)
{
    m_real = 0;
    AAudioStreamBuilder *b = nullptr;
    aaudio_result_t r = AAudio_createStreamBuilder(&b);
    if (r == AAUDIO_OK) {
        AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
        if (dispositivo != 0)
            AAudioStreamBuilder_setDeviceId(b, dispositivo);
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setChannelCount(b, 2);
        AAudioStreamBuilder_setSampleRate(b, Sonido::kFrecuencia);
        AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setDataCallback(b, alPedir, this);
        AAudioStreamBuilder_setErrorCallback(b, alFallar, this);
        AAudioStream *f = nullptr;
        r = AAudioStreamBuilder_openStream(b, &f);
        AAudioStreamBuilder_delete(b);
        if (r == AAUDIO_OK) {
            m_salida = f;
            m_real = AAudioStream_getDeviceId(f);
            if (AAudioStream_getSampleRate(f) != Sonido::kFrecuencia)
                r = AAUDIO_ERROR_INVALID_RATE;
            // Cuatro ráfagas: más seguro contra cortes; el retraso se mide y se corrige al grabar
            AAudioStream_setBufferSizeInFrames(f, AAudioStream_getFramesPerBurst(f) * 4);
        }
    }
    if (r != AAUDIO_OK) {
        cerrar(m_salida);
        m_error = std::string("No se pudo abrir la salida de audio: ") + AAudio_convertResultToText(r);
        return false;
    }
    return true;
}

bool Mezclador::abrirEntrada()
{
    m_cortada.store(false);
    if (abrirEntrada(m_microfono))
        return true;
    // El elegido no se pudo abrir (ej. se desconectó): el que dé Android
    if (m_microfono == 0 || !abrirEntrada(0))
        return false;
    m_error.clear();
    return true;
}

bool Mezclador::abrirEntrada(int microfono)
{
    m_microfonoReal = 0;
    AAudioStreamBuilder *b = nullptr;
    aaudio_result_t r = AAudio_createStreamBuilder(&b);
    if (r == AAUDIO_OK) {
        AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT);
        // Sin esto, con un adaptador USB o un auricular Android toma el micrófono de ese aparato,
        // aunque no tenga ninguno y solo entregue silencio
        if (microfono != 0)
            AAudioStreamBuilder_setDeviceId(b, microfono);
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(b, 1);
        AAudioStreamBuilder_setSampleRate(b, Sonido::kFrecuencia);
        AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
        // Sin los filtros para llamadas, que arruinan una voz cantada
        AAudioStreamBuilder_setInputPreset(b, AAUDIO_INPUT_PRESET_VOICE_RECOGNITION);
        AAudioStream *f = nullptr;
        r = AAudioStreamBuilder_openStream(b, &f);
        AAudioStreamBuilder_delete(b);
        if (r == AAUDIO_OK) {
            m_entrada = f;
            if (AAudioStream_getSampleRate(f) != Sonido::kFrecuencia || AAudioStream_getChannelCount(f) != 1)
                r = AAUDIO_ERROR_INVALID_RATE;
            else
                r = AAudioStream_requestStart(f);
            m_microfonoReal = AAudioStream_getDeviceId(f);
            m_porUsb.store(m_microfonoReal >= 1000000);        // CelularUsb::kPrimerId
        }
    }
    if (r != AAUDIO_OK) {
        cerrar(m_entrada);
        m_error = std::string("No se pudo abrir el micrófono: ") + AAudio_convertResultToText(r);
        return false;
    }
    return true;
}

bool Mezclador::reproducir(int64_t desde)
{
    parar();
    m_error.clear();
    m_alFin.store(false);
    m_perdida.store(false);
    m_sinFin.store(false);
    m_ir.store(-1);
    m_posicion.store(std::max<int64_t>(0, desde));
    if (!abrirSalida())
        return false;
    const aaudio_result_t r = AAudioStream_requestStart(flujo(m_salida));
    if (r != AAUDIO_OK) {
        cerrar(m_salida);
        m_error = std::string("No se pudo empezar a reproducir: ") + AAudio_convertResultToText(r);
        return false;
    }
    if (m_monitor.load() && !empezarEntrada())
        m_error.clear();              // sin micrófono igual se reproduce
    return true;
}

bool Mezclador::empezarEntrada()
{
    if (!abrirEntrada())
        return false;
    m_primero = -1;
    m_colchonInicial.store(reservaMonitor());
    m_seguir.store(true);
    m_hilo = std::thread(&Mezclador::leerMicrofono, this);
    return true;
}

bool Mezclador::escucharSolo()
{
    parar();
    m_error.clear();
    m_perdida.store(false);
    m_soloMonitor.store(true);
    if (!abrirSalida()) {
        m_soloMonitor.store(false);
        return false;
    }
    const aaudio_result_t r = AAudioStream_requestStart(flujo(m_salida));
    if (r != AAUDIO_OK || !empezarEntrada()) {
        if (r != AAUDIO_OK)
            m_error = std::string("No se pudo abrir la salida de audio: ") + AAudio_convertResultToText(r);
        parar();
        return false;
    }
    return true;
}

bool Mezclador::grabar(int64_t desde, int64_t ajuste)
{
    parar();
    m_toma.clear();
    m_medidas.clear();
    m_primero = -1;
    m_desde = std::max<int64_t>(0, desde);
    m_ajuste = ajuste;
    m_grabados.store(0);
    m_pico.store(0);
    m_cortada.store(false);
    m_error.clear();

    // Primero el micrófono: lo que entre antes de que suene la posición inicial se recorta
    if (!abrirEntrada())
        return false;
    if (!abrirSalida()) {
        cerrar(m_entrada);
        return false;
    }
    m_grabando = true;
    m_tomando.store(true);
    m_alFin.store(false);
    m_perdida.store(false);
    m_sinFin.store(true);
    m_ir.store(-1);
    m_posicion.store(m_desde);
    m_colchonInicial.store(reservaMonitor());
    const aaudio_result_t r = AAudioStream_requestStart(flujo(m_salida));
    if (r != AAUDIO_OK) {
        m_error = std::string("No se pudo empezar a reproducir: ") + AAudio_convertResultToText(r);
        parar();
        return false;
    }
    m_seguir.store(true);
    m_hilo = std::thread(&Mezclador::leerMicrofono, this);
    return true;
}

void Mezclador::parar()
{
    m_seguir.store(false);
    if (m_hilo.joinable())
        m_hilo.join();                 // usa los dos flujos: se cierran después
    cerrar(m_entrada);
    cerrar(m_salida);
    m_grabando = false;
    m_tomando.store(false);
    m_soloMonitor.store(false);
}

// AAudio dice qué cuadro salió por el parlante, y cuál entró por el micrófono, en un
// momento dado. Con las dos cosas se sabe a qué parte de la canción corresponde lo grabado.
void Mezclador::medirRetraso()
{
    int64_t cuadroS = 0, tiempoS = 0, cuadroE = 0, tiempoE = 0;
    if (AAudioStream_getTimestamp(flujo(m_salida), CLOCK_MONOTONIC, &cuadroS, &tiempoS) != AAUDIO_OK
        || AAudioStream_getTimestamp(flujo(m_entrada), CLOCK_MONOTONIC, &cuadroE, &tiempoE) != AAUDIO_OK
        || cuadroS <= 0 || cuadroE <= 0)
        return;
    const double entre = double(tiempoE - tiempoS) * Sonido::kFrecuencia / 1e9;
    m_medidas.push_back(cuadroS + int64_t(std::llround(entre)) + m_primero - cuadroE);
}

void Mezclador::leerMicrofono()
{
    std::vector<int16_t> parte(Sonido::kFrecuencia / 200);    // 5 ms: poca demora para el monitor
    const size_t tope = size_t(Sonido::kMaximoMinutos) * 60 * Sonido::kFrecuencia;
    int vueltas = 0;
    while (m_seguir.load()) {
        const aaudio_result_t n = AAudioStream_read(flujo(m_entrada), parte.data(), int32_t(parte.size()),
                                                    100000000LL);
        if (n < 0) {
            m_error = std::string("Se perdió el micrófono: ") + AAudio_convertResultToText(n);
            m_cortada.store(true);
            return;
        }
        if (n == 0)
            continue;
        if (m_monitor.load()) {
            size_t w = m_escrito.load();
            for (int i = 0; i < n; ++i, ++w)
                m_anillo[w % kAnillo] = parte[size_t(i)];
            m_escrito.store(w, std::memory_order_release);
        }
        int pico = 0;
        for (int i = 0; i < n; ++i)
            pico = std::max(pico, std::abs(int(parte[size_t(i)])));
        if (pico > m_pico.load())
            m_pico.store(pico);
        if (!m_tomando.load())
            continue;                  // solo monitor: no se graba
        if (m_primero < 0)
            m_primero = AAudioStream_getFramesRead(flujo(m_entrada)) - n;
        m_toma.insert(m_toma.end(), parte.begin(), parte.begin() + n);
        m_grabados.store(int64_t(m_toma.size()));
        if (++vueltas % 40 == 0 && m_medidas.size() < 200)
            medirRetraso();
        if (m_toma.size() >= tope) {
            m_error = "La grabación llegó al máximo de " + std::to_string(Sonido::kMaximoMinutos) + " minutos";
            m_cortada.store(true);
            return;
        }
    }
    if (m_tomando.load() && m_medidas.empty())
        medirRetraso();
}

#else  // fuera de Android

bool Mezclador::reproducir(int64_t)
{
    m_error = "Este plugin solo tiene audio en Android";
    return false;
}
bool Mezclador::grabar(int64_t, int64_t) { return reproducir(0); }
bool Mezclador::escucharSolo() { return reproducir(0); }
void Mezclador::parar() {}

#endif
