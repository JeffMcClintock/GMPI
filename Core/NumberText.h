#pragma once
/*
#include "Core/NumberText.h"

gmpi::parseDouble("0.76");        // 0.76 under any LC_NUMERIC
gmpi::formatDouble(0.76);         // "0.76" under any LC_NUMERIC
*/

// Number <-> text that never consults the process locale.
//
// atof/strtod/printf honour LC_NUMERIC, and a plugin runs inside a host that may have called
// setlocale(LC_ALL, ""). Under fr_FR "0.76" parses as 0 (it stops at the '.'), and a double
// written with printf comes out as "0,76". Preset XML and the plugin spec are always written
// with a decimal point, so every conversion of them must be locale-independent.

#include <cstdlib>
#include <string>
#include <sstream>
#include <locale>
#include <iomanip>
#include <limits>
#include <clocale>
#if !defined(_WIN32)
#include <locale.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#endif

namespace gmpi
{

// strtod in the "C" locale. Same contract as strtod: parses a prefix, *end (if given) is left
// after it, and a string with no number yields 0 with *end == s.
inline double parseDouble(const char* s, const char** end = nullptr)
{
	if (!s)
	{
		if (end)
			*end = s;
		return 0.0;
	}

	char* e{};
#if defined(_WIN32)
	static _locale_t cLocale = _create_locale(LC_NUMERIC, "C");
	const double v = _strtod_l(s, &e, cLocale);
#else
	static locale_t cLocale = newlocale(LC_NUMERIC_MASK, "C", static_cast<locale_t>(nullptr));
	const double v = strtod_l(s, &e, cLocale);
#endif
	if (end)
		*end = e;
	return v;
}

// Shortest-enough text that round-trips a double (17 significant digits), with a '.' separator.
inline std::string formatDouble(double v)
{
	std::ostringstream oss;
	oss.imbue(std::locale::classic());
	oss << std::setprecision(std::numeric_limits<double>::max_digits10) << v;
	return oss.str();
}

} // namespace gmpi
