#ifndef EFECTOS_H
#define EFECTOS_H

#include <array>
#include <atomic>
#include <memory>

#include "sonido.h"

// Efectos preparados para voces de canciones. Cada uno va de 0 (apagado) a 5.
struct Efectos
{
    int reverb = 0;        // reverberación: de una pieza chica (1) a una sala grande (5)
    int eq = 0;            // ecualización: saca graves que embarran y suma presencia y aire (el 3 es el 5 de antes de la 1.11)
    int comp = 0;          // compresión: empareja lo fuerte y lo suave para que la voz se oiga pareja
    int afinacion = 0;     // lleva cada nota a la más cercana: de suave y natural (1) a robótica (5)
    int eses = 0;          // baja las "s" y "ch" que silban
    int puerta = 0;        // calla el ruido de fondo y las respiraciones entre frases
    int doble = 0;         // suma copias levemente corridas: voz más gruesa, en estéreo

    int ruido = 0;         // cancelación de ruido: baja el ruido parejo, también mientras se canta
    int graves = 0;        // cada banda suma 3 dB por nivel
    int medios = 0;
    int agudos = 0;
    int eco = 0;           // repeticiones: corto (1) a largo y con muchas (5)
    int flanger = 0;       // barrido "de avión"
    int coros = 0;         // 2 a 6 voces más, a los costados

    int ambiente = 0;      // cuánto se nota el lugar
    int lugar = 0;         // baño, catedral, estadio, túnel, teléfono, radio vieja, bajo el agua, otra habitación
                           // (0 si ambiente está apagado)
    int ritmo = 0;         // velocidad, de -50 (la mitad) a 50 (una vez y media). Se aplica primero, aparte: ver ritmo.h

    std::array<int, 17> todos() const
    {
        return {reverb, eq, comp, afinacion, eses, puerta, doble, ruido, graves, medios, agudos, eco, flanger, coros, ambiente, lugar, ritmo};
    }
    bool nada() const
    {
        for (int v : todos())
            if (v != 0)
                return false;
        return true;
    }
    bool soloRitmo() const        // nada más que el ritmo
    {
        Efectos o = *this;
        o.ritmo = 0;
        return o.nada();
    }
    bool operator==(const Efectos &o) const { return todos() == o.todos(); }
    bool operator!=(const Efectos &o) const { return !(*this == o); }
};

// Devuelve el sonido con los efectos (estéreo si hay reverberación, eco, coros, flanger, ambiente o voz doblada, y más largo por la cola).
// nullptr si se canceló.
std::shared_ptr<Sonido> aplicarEfectos(const Sonido &entrada, const Efectos &e, const std::atomic<bool> &cancelar);

#endif // EFECTOS_H
