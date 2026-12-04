#pragma once
#include "GmpiApiCommon.h"

/*
#include "Extensions/StateImporter.h"
*/

namespace gmpi
{
namespace api
{

// Optional, on the plug-in's factory. Lets a plug-in read state it did not write in its present form:
// an earlier version of itself, or the same product built on another plug-in framework.
// The host offers every state chunk here before reading it.
struct DECLSPEC_NOVTABLE IStateImporter : IUnknown
{
	// returnPresetXml: the chunk rewritten as the <Preset> XML this plug-in's parameters are read from.
	// Unhandled (or an empty result): the chunk is read as it is.
	virtual ReturnCode importState(const char* pluginId, int32_t size, const uint8_t* chunk, IString* returnPresetXml) = 0;

	// {5B3E6C52-9A0F-4D7B-B1C4-2E8F6A1D93C7}
	inline static const Guid guid =
	{ 0x5B3E6C52, 0x9A0F, 0x4D7B, { 0xB1, 0xC4, 0x2E, 0x8F, 0x6A, 0x1D, 0x93, 0xC7 } };
};

} // namespace api
} // namespace gmpi
