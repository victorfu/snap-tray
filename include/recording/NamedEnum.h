#pragma once

#include <QLatin1String>
#include <QString>

#include <cstddef>

namespace SnapTray {

// One row of an enum-to-name table used by the recording JSON readers and writers.
template <typename Enum>
struct Named {
    Enum value;
    const char* name;
};

// Name of the value, or the table's first name when the value has no row.
template <typename Enum, size_t N>
const char* nameOf(const Named<Enum> (&table)[N], Enum value)
{
    for (const auto& entry : table) {
        if (entry.value == value) return entry.name;
    }
    return table[0].name;
}

template <typename Enum, size_t N>
Enum valueOf(const Named<Enum> (&table)[N], const QString& name, Enum fallback)
{
    for (const auto& entry : table) {
        if (name == QLatin1String(entry.name)) return entry.value;
    }
    return fallback;
}

} // namespace SnapTray
