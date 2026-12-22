#pragma once
#include <QByteArrayView>
#include <QString>
#include "Cartridge.h"

unsigned scCartridgeProfile(const QString& extension, QByteArrayView data);
