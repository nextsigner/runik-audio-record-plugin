#include "plugin.h"
#include "audiorecordqml.h"
#include <qqml.h>

bool RunikAudioRecordPlugin::registrar()
{
    return qmlRegisterType<AudioRecordQml>("runik.AudioRecord", 1, 0, "AudioRecord") >= 0;
}
