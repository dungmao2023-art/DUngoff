// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QStringList>
// Child process only: isolated engine, source read-only, output new staging file.
int runOfficeConversionWorker(const QStringList& args);
