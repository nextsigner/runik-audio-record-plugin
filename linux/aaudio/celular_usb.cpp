#include "celular_usb.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <netinet/in.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

// Lo que tarda la voz en llegar cuando no hay demoras: el micrófono de Android junta de a
// 21 ms (1024 cuadros), más su propia reserva y el USB. No se puede medir desde acá: lo que falte
// se corrige con "ajuste".
static constexpr int64_t kDemoraNs = 45 * 1000000LL;
static constexpr int64_t kSegundo = 1000000000LL;
static constexpr int64_t kOcioso = 180 * kSegundo;

static int64_t ahora()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * kSegundo + t.tv_nsec;
}

static void dormir(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ---------- Programas ----------

struct Programa { pid_t pid = -1; int salida = -1; int error = 0; };

static Programa arrancar(const std::vector<std::string> &partes)
{
    Programa p;
    int tubo[2];
    if (pipe2(tubo, O_CLOEXEC) != 0) {
        p.error = errno;
        return p;
    }
    std::vector<char *> args;
    for (const std::string &a : partes)
        args.push_back(const_cast<char *>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t f;
    posix_spawn_file_actions_init(&f);
    posix_spawn_file_actions_addopen(&f, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&f, tubo[1], 1);
    posix_spawn_file_actions_adddup2(&f, tubo[1], 2);
    p.error = posix_spawnp(&p.pid, args[0], &f, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&f);
    close(tubo[1]);
    if (p.error != 0) {
        p.pid = -1;
        close(tubo[0]);
        return p;
    }
    p.salida = tubo[0];
    fcntl(p.salida, F_SETFL, O_NONBLOCK);
    return p;
}

// Suma a "texto" lo que haya escrito
static void escuchar(const Programa &p, std::string &texto)
{
    char b[1024];
    for (ssize_t n; p.salida >= 0 && (n = read(p.salida, b, sizeof b)) > 0;)
        texto.append(b, size_t(n));
    if (texto.size() > 8192)
        texto.erase(0, texto.size() - 8192);
}

static void matar(Programa &p)
{
    if (p.pid > 0) {
        kill(p.pid, SIGKILL);
        waitpid(p.pid, nullptr, 0);
    }
    if (p.salida >= 0)
        close(p.salida);
    p.pid = p.salida = -1;
}

// Corre algo corto. Devuelve su código de salida, -1 si no está instalado o -2 si tardó de más
static int correr(const std::vector<std::string> &partes, std::string &texto, int segundos, const std::atomic<bool> &cortar)
{
    texto.clear();
    Programa p = arrancar(partes);
    if (p.pid < 0)
        return -1;
    const int64_t fin = ahora() + segundos * kSegundo;
    while (ahora() < fin && !cortar.load()) {
        escuchar(p, texto);
        int r = 0;
        if (waitpid(p.pid, &r, WNOHANG) == p.pid) {
            escuchar(p, texto);
            p.pid = -1;
            matar(p);
            const int codigo = WIFEXITED(r) ? WEXITSTATUS(r) : 1;
            return codigo == 127 ? -1 : codigo;      // según el sistema, "no existe" llega así
        }
        dormir(10);
    }
    matar(p);
    return -2;
}

// ---------- Aparatos ----------

static std::string linea(const std::string &archivo)
{
    std::ifstream f(archivo);
    std::string s;
    std::getline(f, s);
    return s;
}

static std::mutex s_candado;                  // los de abajo
static std::string s_error;

struct Lista
{
    std::vector<std::string> series;          // el lugar da el id: no cambia mientras Runik esté abierto
    std::map<int, std::shared_ptr<CelularUsb>> abiertos;
};
static Lista &lista() { static Lista l; return l; }

std::string CelularUsb::ultimoError()
{
    std::lock_guard<std::mutex> l(s_candado);
    return s_error;
}

std::vector<CelularUsb::Aparato> CelularUsb::enchufados()
{
    std::vector<Aparato> r;
    const char *otra = std::getenv("RUNIK_USB_SYS");     // para las pruebas
    const std::string raiz = otra ? otra : "/sys/bus/usb/devices";
    DIR *d = opendir(raiz.c_str());
    if (!d)
        return r;
    while (const dirent *e = readdir(d)) {
        const std::string nombre = e->d_name;            // ej. 1-2:1.1, una función del aparato 1-2
        const size_t p = nombre.find(':');
        const std::string esta = raiz + "/" + nombre;
        // La clase de adb
        if (p == std::string::npos || linea(esta + "/bInterfaceClass") != "ff"
            || linea(esta + "/bInterfaceSubClass") != "42" || linea(esta + "/bInterfaceProtocol") != "01")
            continue;
        const std::string aparato = raiz + "/" + nombre.substr(0, p);
        Aparato a{0, linea(aparato + "/serial"), linea(aparato + "/product")};
        if (a.serie.empty())
            continue;
        if (a.nombre.empty())
            a.nombre = "Android";
        std::lock_guard<std::mutex> l(s_candado);
        std::vector<std::string> &s = lista().series;
        size_t i = size_t(std::find(s.begin(), s.end(), a.serie) - s.begin());
        if (i == s.size())
            s.push_back(a.serie);
        a.id = kPrimerId + int(i);
        r.push_back(a);
    }
    closedir(d);
    std::sort(r.begin(), r.end(), [](const Aparato &a, const Aparato &b) { return a.id < b.id; });
    return r;
}

std::shared_ptr<CelularUsb> CelularUsb::buscar(int id)
{
    std::lock_guard<std::mutex> l(s_candado);
    const int i = id - kPrimerId;
    if (i < 0 || i >= int(lista().series.size()))
        return nullptr;
    std::shared_ptr<CelularUsb> &c = lista().abiertos[id];
    if (!c)
        c = std::make_shared<CelularUsb>(lista().series[size_t(i)]);
    return c;
}

// ---------- Conexión ----------

CelularUsb::~CelularUsb()
{
    m_cortar.store(true);
    if (m_hilo.joinable())
        m_hilo.join();
}

void CelularUsb::conectar()
{
    std::lock_guard<std::mutex> l(m_arranque);
    {
        std::lock_guard<std::mutex> c(m_candado);
        m_ultimoUso = ahora();
        const Estado e = m_estado.load();
        if (e == Conectando || e == Listo)
            return;
        m_estado.store(Conectando);
    }
    if (m_hilo.joinable())
        m_hilo.join();                // ya terminó: el estado se cambia al final
    m_hilo = std::thread(&CelularUsb::trabajar, this);
}

void CelularUsb::usar(bool si)
{
    std::lock_guard<std::mutex> l(m_candado);
    m_usos += si ? 1 : -1;
    m_ultimoUso = ahora();
}

int64_t CelularUsb::total()
{
    std::lock_guard<std::mutex> l(m_candado);
    return m_total;
}

int CelularUsb::leer(int64_t &cursor, int16_t *datos, int cuadros, int esperaMs)
{
    std::unique_lock<std::mutex> l(m_candado);
    const auto vivo = [this] { return m_estado.load() == Conectando || m_estado.load() == Listo; };
    m_llego.wait_for(l, std::chrono::milliseconds(esperaMs), [&] { return m_total > cursor || !vivo(); });
    if (m_total <= cursor)
        return vivo() ? 0 : -1;
    const int64_t tope = int64_t(m_anillo.size());
    const int n = int(std::min<int64_t>(cuadros, m_total - cursor));
    for (int i = 0; i < n; ++i, ++cursor)     // si se atrasó más de 5 segundos, esa parte va en silencio
        datos[i] = m_total - cursor > tope ? int16_t(0) : m_anillo[size_t(cursor % tope)];
    return n;
}

bool CelularUsb::momento(int64_t *cuadro, int64_t *ns)
{
    std::lock_guard<std::mutex> l(m_candado);
    if (m_relojes.empty())
        return false;
    // El sonido llega a los saltos. El que llegó más rápido de los últimos segundos dice la hora buena
    int64_t mejor = m_relojes.front().second;
    for (const auto &r : m_relojes)
        mejor = std::min(mejor, r.second);
    *cuadro = m_total;
    *ns = mejor + m_total * kSegundo / kFrecuencia - kDemoraNs;
    return true;
}

void CelularUsb::recibir(const char *datos, size_t bytes, std::string &resto)
{
    resto.append(datos, bytes);
    const size_t n = resto.size() / 4;        // estéreo de 16 bits
    if (n == 0)
        return;
    const int64_t t = ahora();
    {
        std::lock_guard<std::mutex> l(m_candado);
        const auto *b = reinterpret_cast<const unsigned char *>(resto.data());
        for (size_t i = 0; i < n; ++i, b += 4) {
            const int izq = int16_t(uint16_t(b[0] | (b[1] << 8))), der = int16_t(uint16_t(b[2] | (b[3] << 8)));
            m_anillo[size_t(m_total++ % int64_t(m_anillo.size()))] = int16_t((izq + der) / 2);
        }
        m_relojes.emplace_back(t, t - m_total * kSegundo / kFrecuencia);
        while (m_relojes.front().first < t - 3 * kSegundo)
            m_relojes.pop_front();
        m_estado.store(Listo);
    }
    resto.erase(0, n * 4);
    m_llego.notify_all();
}

void CelularUsb::trabajar()
{
    const std::string motivo = sesion();
    {
        std::lock_guard<std::mutex> l(s_candado);
        s_error = motivo;
    }
    {
        std::lock_guard<std::mutex> l(m_candado);
        m_relojes.clear();
        m_estado.store(motivo.empty() ? Suelto : Fallo);
    }
    m_llego.notify_all();
}

// El último error que contó el servidor de scrcpy
static std::string queja(const std::string &texto)
{
    size_t p = texto.rfind("ERROR:");
    if (p == std::string::npos)
        p = texto.rfind("WARN:");
    if (p == std::string::npos)
        return {};
    const size_t fin = texto.find_first_of("\r\n", p);
    return " (" + texto.substr(p, std::min<size_t>(fin == std::string::npos ? 200 : fin - p, 200)) + ")";
}

std::string CelularUsb::sesion()
{
    static const std::string faltaAdb = "falta adb en este Linux (paquete android-tools)";
    static const std::string faltaScrcpy = "falta scrcpy en este Linux (paquete scrcpy)";
    const std::vector<std::string> adb{"adb", "-s", m_serie};
    const auto con = [&adb](std::vector<std::string> mas) { mas.insert(mas.begin(), adb.begin(), adb.end()); return mas; };
    std::string t;

    // El servidor que trae el paquete, y su versión: tienen que ser la misma
    const char *otro = std::getenv("SCRCPY_SERVER_PATH");
    std::string jar = otro ? otro : "/usr/share/scrcpy/scrcpy-server";
    if (!otro && access(jar.c_str(), R_OK) != 0)
        jar = "/usr/local/share/scrcpy/scrcpy-server";
    char version[32] = "";
    if (access(jar.c_str(), R_OK) != 0 || correr({"scrcpy", "--version"}, t, 10, m_cortar) < 0
        || std::sscanf(t.c_str(), "scrcpy %31s", version) != 1)
        return seguir() ? faltaScrcpy : std::string();

    // ¿Está y dio permiso? La primera vez hay que aceptar en la pantalla del celular
    for (const int64_t fin = ahora() + 30 * kSegundo;;) {
        const int r = correr(con({"get-state"}), t, 15, m_cortar);
        if (!seguir())
            return {};
        if (r == -1)
            return faltaAdb;
        if (r == 0 && t.find("device") != std::string::npos)
            break;
        if (t.find("no permissions") != std::string::npos || t.find("insufficient permissions") != std::string::npos)
            return "Linux no deja usar el celular por USB: faltan permisos en /dev/bus/usb";
        if (ahora() > fin)
            return t.find("unauthorized") != std::string::npos
                       ? "falta aceptar «Permitir depuración USB» en la pantalla del celular"
                       : "adb no encuentra el celular";
        dormir(500);
    }

    static const char enCelular[] = "/data/local/tmp/scrcpy-server-runik.jar";
    if (correr(con({"push", jar, enCelular}), t, 30, m_cortar) != 0)
        return seguir() ? "no se pudo copiar scrcpy al celular" : std::string();
    // Un número al azar, para no chocar con otro scrcpy
    char scid[16];
    std::snprintf(scid, sizeof scid, "%08x", unsigned((ahora() ^ (int64_t(getpid()) << 16)) & 0x7fffffff));
    if (correr(con({"forward", "tcp:0", std::string("localabstract:scrcpy_") + scid}), t, 10, m_cortar) != 0)
        return seguir() ? "adb no pudo abrir la conexión" : std::string();
    size_t cifra = t.find_last_of("0123456789");
    while (cifra != std::string::npos && cifra > 0 && std::isdigit(static_cast<unsigned char>(t[cifra - 1])))
        --cifra;
    const int puerto = cifra == std::string::npos ? 0 : std::atoi(t.c_str() + cifra);

    // Voz sin los filtros para llamadas, que arruinan una voz cantada (igual que en Android)
    Programa servidor = arrancar(con({"shell", std::string("CLASSPATH=") + enCelular
        + " app_process / com.genymobile.scrcpy.Server " + version + " scid=" + scid
        + " log_level=info video=false control=false audio=true audio_source=mic-voice-recognition"
          " audio_codec=raw tunnel_forward=true raw_stream=true cleanup=false"}));

    std::string dicho, motivo, resto;
    int s = -1;
    bool llego = false;
    int64_t ultimo = ahora();                 // el último sonido, o el comienzo
    while (seguir()) {
        escuchar(servidor, dicho);
        if (s < 0) {                          // el servidor tarda en abrir: hasta entonces adb corta
            s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(uint16_t(puerto));
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (connect(s, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) {
                close(s);
                s = -1;
            }
        }
        pollfd p{s, POLLIN, 0};
        if (s >= 0 && poll(&p, 1, 200) > 0) {
            char b[16384];
            const ssize_t n = recv(s, b, sizeof b, 0);
            if (n > 0) {
                recibir(b, size_t(n), resto);
                llego = true;
                ultimo = ahora();
            } else {
                close(s);
                s = -1;
                if (llego) {
                    motivo = "se cortó la conexión con el celular";
                    break;
                }
            }
        }
        int r = 0;
        if (!llego && servidor.pid > 0 && waitpid(servidor.pid, &r, WNOHANG) == servidor.pid) {
            servidor.pid = -1;
            escuchar(servidor, dicho);
            motivo = "scrcpy no pudo abrir el micrófono del celular";
            break;
        }
        if (servidor.pid < 0 && !llego) {
            motivo = faltaAdb;
            break;
        }
        if (ahora() - ultimo > (llego ? 3 : 15) * kSegundo) {
            motivo = "el celular no manda sonido";
            break;
        }
        {
            std::lock_guard<std::mutex> l(m_candado);
            if (m_usos <= 0 && ahora() - m_ultimoUso > kOcioso)
                break;                        // nadie lo usa: se suelta el micrófono
        }
        if (s < 0)
            dormir(100);
    }
    if (!motivo.empty())
        motivo += queja(dicho);
    if (s >= 0)
        close(s);                             // con esto el servidor termina en el celular
    matar(servidor);
    const std::atomic<bool> no{false};
    correr(con({"forward", "--remove", "tcp:" + std::to_string(puerto)}), t, 2, no);
    return seguir() ? motivo : std::string();
}
