#ifndef RUNIK_CELULAR_USB_H
#define RUNIK_CELULAR_USB_H

// El micrófono de un celular enchufado por USB, para Runik Linux. Lo manda el servidor de scrcpy
// (paquetes scrcpy y android-tools): PCM sin comprimir, sin ventana ni video. Ver README.md

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

class CelularUsb
{
public:
    enum Estado { Suelto, Conectando, Listo, Fallo };
    static constexpr int kFrecuencia = 48000;      // la de scrcpy
    static constexpr int kPrimerId = 1000000;      // los de ALSA son mucho más chicos

    struct Aparato { int id; std::string serie, nombre; };
    // Los enchufados con la depuración USB prendida. Lee /sys: no arranca adb
    static std::vector<Aparato> enchufados();
    static std::shared_ptr<CelularUsb> buscar(int id);
    static std::string ultimoError();

    explicit CelularUsb(std::string serie) : m_serie(std::move(serie)) {}
    ~CelularUsb();
    CelularUsb(const CelularUsb &) = delete;
    CelularUsb &operator=(const CelularUsb &) = delete;

    void conectar();                  // vuelve enseguida: ver estado()
    Estado estado() const { return m_estado.load(); }
    void usar(bool si);               // sin nadie que lo use se desconecta solo a los 3 minutos
    int64_t total();                  // cuadros recibidos desde siempre
    // Copia desde "cursor" y lo adelanta. 0 = todavía no llegó nada, -1 = se cortó
    int leer(int64_t &cursor, int16_t *datos, int cuadros, int esperaMs);
    // En qué momento (CLOCK_MONOTONIC) entró por el micrófono el cuadro "cuadro"
    bool momento(int64_t *cuadro, int64_t *ns);

private:
    void trabajar();
    std::string sesion();             // devuelve por qué terminó, o vacío si se cortó a pedido
    bool seguir() const { return !m_cortar.load(); }
    void recibir(const char *datos, size_t bytes, std::string &resto);

    const std::string m_serie;
    std::atomic<Estado> m_estado{Suelto};
    std::atomic<bool> m_cortar{false};
    std::mutex m_arranque;            // para m_hilo
    std::thread m_hilo;

    std::mutex m_candado;             // lo que sigue
    std::condition_variable m_llego;
    std::vector<int16_t> m_anillo = std::vector<int16_t>(size_t(kFrecuencia) * 5, 0);
    int64_t m_total = 0;
    std::deque<std::pair<int64_t, int64_t>> m_relojes;   // (cuándo llegó, cuándo - lo que dura lo recibido)
    int m_usos = 0;
    int64_t m_ultimoUso = 0;
};

#endif // RUNIK_CELULAR_USB_H
