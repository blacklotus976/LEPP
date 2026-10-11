// LEPPFQmlLog.h
// One consistent log prefix for every LEPPF (the C++ IGame that replaces
// new_attempt's Python launcher) component, instead of each file inventing
// its own tag.
#pragma once
#include <QDebug>
#define LEPPF_LOG() qDebug().noquote() << "[LEPPF]"
#define LEPPF_WARN() qWarning().noquote() << "[LEPPF]"
