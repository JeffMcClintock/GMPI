#pragma once
/*
#include "Hosting/processor_holder.h"

gmpi::hosting::gmpi_processor plugin;
*/

#include <atomic>
#include <span>
#include <variant>
#include <unordered_map>
#include "controller_holder.h"
#include "GmpiApiAudio.h"
#include "GmpiSdkCommon.h"
#include "Hosting/xml_spec_reader.h"
#include "Hosting/message_queues.h"

namespace gmpi
{
namespace hosting
{

class EventQue
{
	std::vector<gmpi::api::Event> events;

public:
	EventQue(size_t capacity = 1000)
	{
		events.reserve(capacity);
	}

	void push(gmpi::api::Event event)
	{
		// insert in sorted order, after any events at the same time, so they keep the order they were pushed in.
		auto it = std::upper_bound(events.begin(), events.end(), event, [](const gmpi::api::Event& a, const gmpi::api::Event& b)
			{ return a.timeDelta < b.timeDelta;	}
		);

		// A newer PinSet on the same pin at the same time supersedes the older one, whose blob pointer the new value may have invalidated.
		if (event.eventType == gmpi::api::EventType::PinSet)
		{
			for (auto j = it; j != events.begin() && (j - 1)->timeDelta == event.timeDelta; --j)
			{
				auto& older = *(j - 1);
				if (older.eventType == gmpi::api::EventType::PinSet && older.pinIdx == event.pinIdx)
				{
					older = event;
					return;
				}
			}
		}

		events.insert(it, event);
	}

	gmpi::api::Event* head()
	{
		if (events.empty())
			return {};

		// create linked list.
		for (int i = 1; i < events.size(); ++i)
		{
			events[i - 1].next = &events[i];
		}

		events.back().next = {};

		return &events[0];
	}

	void clear()
	{
		events.clear();
	}

	// How many events are queued for the next process() call. For a host that
	// needs to report whether anything was actually scheduled - "nothing
	// happened" and "nothing was asked for" are otherwise indistinguishable.
	size_t size() const
	{
		return events.size();
	}
};

/*  DEAD CODE -- COMMENTED OUT, AND IT READS LIKE LIVE CODE.

    The GmpiParameter below, setBlob() included, is NOT COMPILED. The
    real one comes from controller_holder.h, included at the top of this
    file, and its setBlob() stores the data correctly.

    This block has now misled two investigations into "the processor
    discards every blob it is handed", because setBlob() here returns an
    unconditional true with its store commented out -- which would be a
    real defect if any of it were built. Measured 2026-08-23: a log line
    inside this setBlob() never fires, while blobs reach the processor
    normally (13232 bytes on parameter 1 in TIDE).

    Delete it or revive it; leaving it looking live is the one option
    that keeps costing people time.

struct GmpiParameter : public QueClient // also host-controls, might need to rename it.
{
	const paramInfo* info{};

	//double valueReal = 0.0;
	//double valueLo = 0.0;
	//double valueHi = 1.0;

	// Holds either a numeric value (double) or a textual/blob value (std::vector<uint8_t>).
	std::variant<double, std::vector<uint8_t>> value_{};

	void setToDefault()
	{
		if (is_scalar(info->datatype))
		{
			value_ = gmpi::parseDouble(info->default_value_s.c_str());
		}
		else
		{
			value_ = std::vector<uint8_t>{}; // TODO: proper default for string/blob
		}
	}

	bool setNormalised(double value)
	{
		const auto newValueReal = valueLo + value * (valueHi - valueLo);

		const bool r = newValueReal != valueReal;

		valueReal = newValueReal;

		return r;
	}

	bool setReal(double value)
	{
		const bool r = value != valueReal;

		valueReal = value;

		return r;
	}

	double normalisedValue() const
	{
		if (valueHi == valueLo)
			return 0.0; // avoid divide by zero.
		return (valueReal - valueLo) / (valueHi - valueLo);
	}

	double real2Normalized(double r) const
	{
		if (valueHi == valueLo)
			return 0.0; // avoid divide by zero.
		return (r - valueLo) / (valueHi - valueLo);
	}

	double normalized2Real(double n) const
	{
		return valueLo + n * (valueHi - valueLo);
	}

	// BLOB based parameters
	bool setBlob(std::span<const uint8_t> data)
	{
		//value_ = std::vector<uint8_t>(data.begin(), data.end());
		return true;
	}

	int queryQueMessageLength(int availableBytes) override
	{
		return sizeof(double);
	}

	void getQueMessage(class my_output_stream& outStream, int messageLength) override
	{
		const bool hostNeedsParameterUpdate{};
		const int32_t voice{};

		outStream << info->id;
		outStream << id_to_long("ppc2");
		outStream << messageLength;

		outStream << valueReal;
	}
};
*/

class PatchManager
{
public:
	std::unordered_map<int, GmpiParameter> parameters;

	PatchManager() = default;

	void init(gmpi::hosting::pluginInfo const& info)
	{
		for (const auto& param : info.parameters)
		{
			//assert(param.id != -1 || param.hostConnect != gmpi::hosting::HostControls::None);
			//		if (param.id >= 0)
			{
				gmpi::hosting::GmpiParameter p;
				p.info = &param;
//				p.id = param.id; // > -1 ? param.id : (-2 - (int)param.hostConnect);
				//p.valueReal = atof(param.default_value_s.c_str()); // param.default_value; // atof(param.default_value.c_str());
				//p.valueLo = param.minimum;
				//p.valueHi = param.maximum;

				p.setToDefault();
				parameters[param.id] = p;
			}
		}
	}

	GmpiParameter* getParameter(int id)
	{
		if (auto it = parameters.find(id); it != parameters.end())
			return &(it->second);

		return {};
	}

	// return the parameter only if it changed.
	GmpiParameter* setParameterNormalised(int id, double value)
	{
		auto it = parameters.find(id);
		if (it == parameters.end())
			return {};

		auto& param = it->second;

		if (param.setNormalised(value))
			return &param;

		return {};
	}

	// return the parameter only if it changed.
	GmpiParameter* setParameterReal(int id, double value)
	{
		auto it = parameters.find(id);
		if (it == parameters.end())
			return {};

		auto& param = it->second;

		if (value == param.valueReal())
			return {};

		param.setReal(value);
		return &param;
	}
};

// Receives what the processor sends on its MIDI output pins (MidiOutPin::send). Called on the audio
// thread inside IProcessor::process(), so implementations must not allocate or lock.
struct IMidiOutputSink
{
	// port: the pin's ordinal among the plugin's MIDI output pins (matches the wrapper's event bus/port order).
	// timestamp: block-relative sample offset. bytes: MIDI 1.0 or MIDI 2.0 UMP (gmpi::midi2::isMidi2Message), valid only during the call.
	virtual void onMidiOut(int32_t port, int32_t timestamp, std::span<const uint8_t> bytes) = 0;
};

struct gmpi_processor : public gmpi::hosting::interThreadQueUser // _holder ??
	, public gmpi::api::IProcessorHost
{
	gmpi::hosting::pluginInfo const* info{};

	gmpi::shared_ptr<gmpi::api::IProcessor> processor;
	EventQue events;
	PatchManager patchManager;

	// Scratch for onQueMessageReady's blob arm, which runs on the AUDIO thread
	// when a chunk push arrives. resize() keeps the high-water capacity, so
	// after the first (unavoidable) growth the arm is allocation-free; the
	// per-message vector it replaces heap-allocated on every arrival.
	std::vector<uint8_t> blobScratch;
	QueuedUsers pendingControllerQueueClients; // parameters waiting to be sent to GUI
	int MidiInputPinIdx = -1;
	IMidiOutputSink* midiOutputSink{}; // set by the wrapper; MIDI output is dropped while null.
    std::vector<gmpi::hosting::GmpiParameter*> nativeParams;

	int32_t blockSize = 512;
	float sampleRate = 44100.0f;

	// Samples of latency the processor last reported via setLatency (any thread, often audio).
	// Wrappers poll it to learn of a change, then tell their host on its own required thread.
	std::atomic<int32_t> latency{};
	int32_t getLatency() const { return latency.load(std::memory_order_relaxed); }

    void init(gmpi::hosting::pluginInfo const& info);
	bool start_processor(gmpi::api::IProcessorHost* host, gmpi::hosting::pluginInfo const& info, int32_t blockSize, float sampleRate);
	void setParameterNormalizedFromDaw(gmpi::hosting::pluginInfo const& info, int sampleOffset, int id, double value, bool sendToEditor = false);
    // Audio thread, each block before process(). Sends the value to the DSP only when it changed; omit a value the host marks invalid.
    void setHostControlFromDaw(gmpi::hosting::HostControls hc, double value);
	void sendParameterToProcessor(gmpi::hosting::pluginInfo const& info, GmpiParameter* param, int sampleOffset);

	bool onQueMessageReady(int handle, int msg_id, gmpi::hosting::my_input_stream& p_stream) override;

//	gmpi::ReturnCode setPin(int32_t timestamp, int32_t pinId, int32_t size, const uint8_t* data);

	void setPresetUnsafe(std::string& chunk);
	// Reads a <Preset> into 'store': its stateful parameters, and defaults for those it omits. setPresetUnsafe() is this on the live store.
	static void readPreset(PatchManager& store, const std::string& chunk);
	std::string getPresetUnsafe();

	// IAudioPluginHost
	gmpi::ReturnCode setPin(int32_t timestamp, int32_t pinId, int32_t size, const uint8_t* data) override;
	gmpi::ReturnCode setPinStreaming(int32_t timestamp, int32_t pinId, bool isStreaming) override;
	gmpi::ReturnCode setLatency(int32_t latency) override;
	gmpi::ReturnCode sleep() override;
	int32_t getBlockSize() override;
	float getSampleRate() override;
	int32_t getHandle() override;

	GMPI_QUERYINTERFACE_METHOD(gmpi::api::IProcessorHost);
	GMPI_REFCOUNT_NO_DELETE;
};

} // namespace hosting
} // namespace gmpi
