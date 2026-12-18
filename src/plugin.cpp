#include "plugin.h"
#include "audiorecordqml.h"
#include "multipista.h"
#include "transferencia.h"
#include <qqml.h>

bool RunikAudioRecordPlugin::registrar()
{
    static const char modulo[] = "runik.AudioRecord";
    return qmlRegisterType<AudioRecordQml>(modulo, 1, 0, "AudioRecord") >= 0
           && qmlRegisterType<Multipista>(modulo, 1, 0, "Multipista") >= 0
           && qmlRegisterType<Transferencia>(modulo, 1, 0, "Transferencia") >= 0;
}
