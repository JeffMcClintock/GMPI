#include "Hosting/controller_holder.h"

#include <string>
#include <vector>
#include <unordered_set>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "tinyXml2/tinyxml2.h"

extern "C"
gmpi::ReturnCode MP_GetFactory(void** returnInterface);

namespace gmpi
{
namespace hosting
{

std::vector<GmpiParameter*> nativeParamsByTag(pluginInfo const& info, std::unordered_map<int, GmpiParameter>& parameters)
{
	std::vector<GmpiParameter*> r;
	for (auto& paramInfo : info.parameters)
	{
		if (paramInfo.dawTag > -1)
			r.push_back(&parameters[paramInfo.id]);
	}

	std::sort(r.begin(), r.end(), [](const GmpiParameter* a, const GmpiParameter* b) { return a->info->dawTag < b->info->dawTag; });
	return r;
}

void gmpi_controller_holder::init(gmpi::hosting::pluginInfo& pinfo)
{
	info = &pinfo;
	patchManager.init(pinfo);

	nativeParams = nativeParamsByTag(pinfo, patchManager.parameters);
}

void gmpi_controller_holder::initUi(gmpi::api::IUnknown* unknownEditor)
{
	// we're borrowing 'unknownEditor', not adopting it: queryInterface addRefs,
	// whereas constructing a shared_ptr from the raw pointer would steal the caller's reference.
	gmpi::shared_ptr<gmpi::api::IEditor> editor;
	if (unknownEditor)
		unknownEditor->queryInterface(&gmpi::api::IEditor::guid, editor.put_void());

	if(editor.isNull())
	{
		assert(false); // not an IEditor
		return;
	}
	
	m_editors.push_back(editor.get());

	constexpr int32_t voice{};

	for (auto& pin : info->guiPins)
	{
		if (auto* param = patchManager.getParameter(pin.parameterId); param)
		{
			switch (pin.parameterFieldType)
			{
			case gmpi::Field::Normalized:
			{
				const float valueNormalized = static_cast<float>(param->normalisedValue());
				editor->setPin(pin.id, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
			}
			break;

			case gmpi::Field::Value:
			{
				switch (pin.datatype)
				{
				case gmpi::PinDatatype::Float32:
				{
					const float value = static_cast<float>(param->valueReal());
					editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
				}
				break;

				case gmpi::PinDatatype::Float64:
				{
					const double value = param->valueReal();
					editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
				}
				break;

				case gmpi::PinDatatype::Int32:
				{
					const int32_t value = static_cast<int32_t>(std::round(param->valueReal()));
					editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
				}
				break;

				case gmpi::PinDatatype::Bool:
				{
					const bool value = static_cast<bool>(std::round(param->valueReal()));
					editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
				}
				break;

				// A String parameter holds a vector<uint8_t> in the same variant
				// arm a Blob does (see GmpiParameter::setToDefault), and a
				// String PIN takes the same raw bytes - which is what the
				// "ppc3" queue message and notifyGui both already hand it. This
				// arm had Blob alone, so a plug-in whose editor read a text pin
				// got its initial value from nowhere and asserted below.
				case gmpi::PinDatatype::String:
				case gmpi::PinDatatype::Blob:
				{
					const auto& value = std::get<std::vector<uint8_t>>(param->value_); // param->value_;
					editor->setPin(pin.id, 0, static_cast<int32_t>(value.size()), value.data());
					editor->notifyPin(pin.id, voice);
				}
				break;

				default:
					assert(false); // unsupported type.
					break;
				}
			}
			break;

			default:
				assert(false); // unsupported type.
			}
		}
		else
		{
			// non-parameter pins
			const auto def = gmpi::parseDouble(pin.default_value.c_str());

			switch (pin.datatype)
			{
			case gmpi::PinDatatype::Float32:
			{
				const float value = static_cast<float>(def);
				editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
			}
			break;

			case gmpi::PinDatatype::Float64:
				editor->setPin(pin.id, 0, sizeof(def), reinterpret_cast<const uint8_t*>(&def));
				break;

			case gmpi::PinDatatype::String:
				editor->setPin(pin.id, 0, static_cast<int32_t>(pin.default_value.size()), reinterpret_cast<const uint8_t*>(pin.default_value.data()));
				break;

			case gmpi::PinDatatype::Enum:
			case gmpi::PinDatatype::Int32:
			{
				const int32_t value = static_cast<int32_t>(std::round(def));
				editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
			}
			break;

			case gmpi::PinDatatype::Bool:
			{
				const bool value = static_cast<bool>(std::round(def));
				editor->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
			}
			break;

			case gmpi::PinDatatype::Blob:
			{
				// TODO !!! const bool value = static_cast<bool>(std::round(def));
				Blob test;
				editor->setPin(pin.id, 0, static_cast<int32_t>(test.size()), test.data());
			}
			break;

			default:
				assert(false); // unsupported type.
			}
		}
	}
}

gmpi::ReturnCode gmpi_controller_holder::unRegisterGui(gmpi::api::IUnknown* editor)
{
#if _HAS_CXX20
	std::erase(m_editors, editor);
#else
	if (auto it = find(m_editors.begin(), m_editors.end(), editor); it != m_editors.end())
		m_editors.erase(it);
#endif

	// an editor closed mid-drag never sends the release, which would leave the host's gesture open.
	if (m_editors.empty())
	{
		for (auto& [handle, param] : patchManager.parameters)
			setGrab(&param, false);
	}

	return gmpi::ReturnCode::Ok;
}

void gmpi_controller_holder::initUi(gmpi::api::IParameterObserver* gui)
{
	for (auto& pin : info->guiPins)
	{
		for (auto& param_info : info->parameters)
		{
			if (param_info.id == pin.parameterId)
			{
				if (auto* param = patchManager.getParameter(param_info.id); param)
				{
					switch (pin.parameterFieldType)
					{
					case gmpi::Field::Normalized:
					{
						const float valueNormalized = static_cast<float>(param->normalisedValue());
						gui->setParameter(param->info->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
					}
					break;

					case gmpi::Field::Value:
					{
						switch (pin.datatype)
						{
						case gmpi::PinDatatype::Float32:
						{
							const float value = static_cast<float>(param->valueReal());
							gui->setParameter(param->info->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&value));
						}
						break;

						case gmpi::PinDatatype::Int32:
						{
							const int32_t value = static_cast<int32_t>(std::round(param->valueReal()));
							gui->setParameter(param->info->id, pin.parameterFieldType, 0, sizeof(int32_t), reinterpret_cast<const uint8_t*>(&value));
						}
						break;

					case gmpi::PinDatatype::Bool:
					{
						const bool value = static_cast<bool>(std::round(param->valueReal()));
						gui->setParameter(param->info->id, pin.parameterFieldType, 0, sizeof(bool), reinterpret_cast<const uint8_t*>(&value));
					}
					break;
					default:
						assert(false); // unsupported type.
					}
				}
				break;

				default:
					assert(false); // unsupported
					break;
				}

//					gmpi::hosting::my_msg_que_output_stream s(getQueueToDsp(), param->parameterHandle_, "ppc\0"); // "ppc"
				}
			}
		}
	}
}

void gmpi_controller_holder::notifyGui(GmpiParameter* param)
{
	constexpr int voice{};

	for (auto& pin : info->guiPins)
	{
		if (pin.parameterId != param->info->id)
			continue;

		for (auto* gui : m_editors)
		{
			switch (pin.parameterFieldType)
			{
			case gmpi::Field::Normalized:
			{
				const float valueNormalized = static_cast<float>(param->normalisedValue());
				gui->setPin(pin.id, voice, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
				gui->notifyPin(pin.id, voice);
			}
			break;

			case gmpi::Field::Value:
			{
				switch (pin.datatype)
				{
				case gmpi::PinDatatype::Float32:
				{
					const float value = static_cast<float>(param->valueReal());
					gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
					gui->notifyPin(pin.id, voice);
				}
				break;

				case gmpi::PinDatatype::Float64:
				{
					const double value = param->valueReal();
					gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
					gui->notifyPin(pin.id, voice);
				}
				break;

				case gmpi::PinDatatype::Int32:
				{
					const int32_t value = static_cast<int32_t>(std::round(param->valueReal()));
					gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
					gui->notifyPin(pin.id, voice);
				}
				break;

			case gmpi::PinDatatype::Bool:
			{
				const bool value = static_cast<bool>(std::round(param->valueReal()));
				gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
				gui->notifyPin(pin.id, voice);
			}
			break;

			case gmpi::PinDatatype::Blob:
			case gmpi::PinDatatype::String:
			{
				// The non-scalar arm, which used to fall through to the
				// assert below. Every OTHER push to an editor now has one -
				// initUi's Value switch and the "ppc3" queue message - so the
				// one path that lacked it was the one a host uses to say "this
				// parameter changed, tell the GUI", and any host that said it
				// about a blob asserted in a debug build. (initUi covered Blob
				// but not String; the missing label was added with this arm, so
				// the three agree rather than two of them agreeing.)
				//
				// Raw bytes, exactly as the "ppc3" arm of onQueMessageReady
				// delivers them: a String pin's value IS its bytes, and a Blob
				// pin's is whatever the plug-in put there. Base64 belongs to
				// the preset FILE, not to this in-memory hand-off.
				//
				// get_if rather than get, unlike the sites above: this arm is
				// reached for EVERY stateful parameter at once when a host
				// reverts a patch, so a spec whose pin datatype disagrees with
				// its parameter's would throw out of a UI update rather than
				// mismatching one parameter. Say so in a debug build and leave
				// the pin alone in a release one.
				const auto* value = std::get_if<std::vector<uint8_t>>(&param->value_);
				assert(value); // pin says text/binary, parameter holds a number

				if (value)
				{
					gui->setPin(pin.id, 0, static_cast<int32_t>(value->size()), value->data());
					gui->notifyPin(pin.id, voice);
				}
			}
			break;

			default:
				assert(false); // unsupported type.
			}
		}
		break;

		default:
			assert(false); // unsupported
			break;
		}
		}
	}
}

void gmpi_controller_holder::setPinFromUi(int32_t pinId, int32_t voice, std::span<const std::byte> data) //int32_t size, const void* data)
{
	for (auto& pin : info->guiPins)
	{
		if (pin.id == pinId && pin.parameterId != -1)
		{
			for (auto& param_info : info->parameters)
			{
				if (param_info.id == pin.parameterId)
				{
					if (auto* param = patchManager.getParameter(param_info.id); param)
					{
						bool changed{};

						switch (pin.parameterFieldType)
						{
						case gmpi::Field::Normalized:
						{
							assert(data.size() == sizeof(float));
							const float valueNormalized = *reinterpret_cast<const float*>(data.data());

							changed = param->setNormalised(static_cast<double>(valueNormalized));
						}
						break;

						case gmpi::Field::Value:
						{
							switch (pin.datatype)
							{
							case gmpi::PinDatatype::Float32:
							{
								assert(data.size() == sizeof(float));
								const float value = *reinterpret_cast<const float*>(data.data());
								changed = param->setReal(static_cast<double>(value));
							}
							break;

							case gmpi::PinDatatype::Float64:
							{
								assert(data.size() == sizeof(double));
								changed = param->setReal(*reinterpret_cast<const double*>(data.data()));
							}
							break;

							case gmpi::PinDatatype::String:
							case gmpi::PinDatatype::Blob:
								changed = param->setBlob({ reinterpret_cast<const uint8_t*>(data.data()), data.size() });
								break;

							case gmpi::PinDatatype::Int32:
							{
								assert(data.size() == sizeof(int32_t));
								const int32_t value = *reinterpret_cast<const int32_t*>(data.data());
								changed = param->setReal(static_cast<double>(value));
							}
							break;

						case gmpi::PinDatatype::Bool:
						{
							assert(data.size() == sizeof(bool));
							const bool value = *reinterpret_cast<const bool*>(data.data());
							changed = param->setReal(static_cast<double>(value));
						}
						break;
						default:
							assert(false); // unsupported type.
						}
					}
					break;

					case gmpi::Field::Grab: // mouse-down on the control: no value change
					{
						assert(data.size() == sizeof(bool));
						setGrab(param, *reinterpret_cast<const bool*>(data.data()));
					}
					break;

					default:
						assert(false); // unsupported
						break;
					}

						if(changed)
						{
							//// updateProcessor
							//pendingControllerQueueClients.AddWaiter(param);

#if 0 // not used currently
							// update parameter-watchers
							for (auto* gui : m_guis)
							{
								gui->setParameter(param->id, pin.parameterFieldType, voice, static_cast<int32_t>(data.size()), reinterpret_cast<const uint8_t*>(data.data()));
							}
#endif
							// editors too.
							for (auto* gui : m_editors)
							{
								for (auto& pin : info->guiPins)
								{
									for (auto& param_info : info->parameters)
									{
										if (param_info.id == pin.parameterId)
										{
											if (auto* param = patchManager.getParameter(param_info.id); param)
											{
												switch (pin.parameterFieldType)
												{
												case gmpi::Field::Normalized:
												{
													const float valueNormalized = static_cast<float>(param->normalisedValue());
													gui->setPin(pin.id, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
													//gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
												}
												break;

												case gmpi::Field::Value:
												{
													switch (pin.datatype)
													{
													case gmpi::PinDatatype::Float32:
													{
														const float value = static_cast<float>(param->valueReal());
														gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
														//							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&value));
													}
													break;

													case gmpi::PinDatatype::Float64:
													{
														const double value = param->valueReal();
														gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
													}
													break;

													case gmpi::PinDatatype::String:
													case gmpi::PinDatatype::Blob:
														if (const auto* value = std::get_if<std::vector<uint8_t>>(&param->value_); value)
															gui->setPin(pin.id, 0, static_cast<int32_t>(value->size()), value->data());
														break;

													case gmpi::PinDatatype::Int32:
													{
														const int32_t value = static_cast<int32_t>(std::round(param->valueReal()));
														gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
														//							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(int32_t), reinterpret_cast<const uint8_t*>(&value));
													}
													break;

											case gmpi::PinDatatype::Bool:
											{
												const bool value = static_cast<bool>(std::round(param->valueReal()));
												gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
												//							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(bool), reinterpret_cast<const uint8_t*>(&value));
											}
											break;
											default:
												assert(false); // unsupported type.
											}
										}
										break;

										default:
											assert(false); // unsupported
											break;
										}

												//					gmpi::hosting::my_msg_que_output_stream s(getQueueToDsp(), param->parameterHandle_, "ppc\0"); // "ppc"
											}
										}
									}
								}
							}

							// update DAW
							onParameterChangedByPlugin(param);
						}
					}

					//auto param = tagToParameter[pin.parameterId];
					//setParameterValue({ data, static_cast<size_t>(size) }, param->parameterHandle_, pin.parameterFieldType, voice);
					break;
				}
			}
			break;
		}
	}
}

bool gmpi_controller_holder::onQueMessageReady(int handle, int msg_id, gmpi::hosting::my_input_stream& strm)
{
	switch (msg_id)
	{
	case gmpi::hosting::id_to_long("ppc2"): // "ppc2" Patch parameter change, always sent as a double
	{
		constexpr int voice{};

		double val{};
		strm >> val;

		if (auto param = patchManager.setParameterReal(handle, val); param)
		{
			notifyPluginController(param);
#if 0 // not used currently
			// parameter watchers
			for (auto& pin : info->guiPins)
			{
				if (pin.parameterId == param->id)
				{

					for (auto* gui : m_guis)
					{
						const float valueNormalized = static_cast<float>(param->normalisedValue());
						gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));

//						gui->setParameter(param->id, pin.parameterFieldType, voice, static_cast<int32_t>(data.size()), reinterpret_cast<const uint8_t*>(data.data()));
						switch (pin.datatype)
						{
						case gmpi::PinDatatype::Float32:
						{
							const float value = static_cast<float>(param->valueReal);
							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&value));
						}
						break;

						case gmpi::PinDatatype::Int32:
						{
							const int32_t value = static_cast<int32_t>(std::round(param->valueReal));
							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(int32_t), reinterpret_cast<const uint8_t*>(&value));
						}
						break;

						case gmpi::PinDatatype::Bool:
						{
							const bool value = static_cast<bool>(std::round(param->valueReal));
							gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(bool), reinterpret_cast<const uint8_t*>(&value));
						}
						break;
						default:
							assert(false); // unsupported type.
						}
						break;
					}
				}
			}
#endif
            constexpr int32_t voice{0};
            
            // editors too.
            for (auto* gui : m_editors)
            {
                for (auto& pin : info->guiPins)
                {
                    if (param->info->id != pin.parameterId)
                        continue;

                    switch (pin.parameterFieldType)
                    {
                    case gmpi::Field::Normalized:
                    {
                        const float valueNormalized = static_cast<float>(param->normalisedValue());
                        gui->setPin(pin.id, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
                        
                        gui->notifyPin(pin.id, voice);
                        //gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
                    }
                    break;

                    case gmpi::Field::Value:
                    {
                        switch (pin.datatype)
                        {
                        case gmpi::PinDatatype::Float32:
                        {
                            const float value = static_cast<float>(param->valueReal());
                            gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
                            gui->notifyPin(pin.id, voice);
                            //                            gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&value));
                        }
                        break;

                        case gmpi::PinDatatype::Float64:
                        {
                            const double value = param->valueReal();
                            gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
                            gui->notifyPin(pin.id, voice);
                        }
                        break;

                        case gmpi::PinDatatype::Int32:
                        {
                            const int32_t value = static_cast<int32_t>(std::round(param->valueReal()));
                            gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
                            gui->notifyPin(pin.id, voice);
                            //                            gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(int32_t), reinterpret_cast<const uint8_t*>(&value));
                        }
                        break;

                        case gmpi::PinDatatype::Bool:
                        {
                            const bool value = static_cast<bool>(std::round(param->valueReal()));
                            gui->setPin(pin.id, 0, sizeof(value), reinterpret_cast<const uint8_t*>(&value));
                            gui->notifyPin(pin.id, voice);
                            //                            gui->setParameter(param->id, pin.parameterFieldType, 0, sizeof(bool), reinterpret_cast<const uint8_t*>(&value));
                        }
                        break;
                                
                        default:
                            assert(false); // unsupported type.
                        }
                    }
					break;

					default:
						assert(false); // unsupported
						break;
					}
                }
            }
		}

		return true;
	}
	break;

	case gmpi::hosting::id_to_long("ppc3"): // "ppc3" Patch parameter change, always sent as a BLOB
	{
		constexpr int voice{};

		int32_t size{};
		strm >> size;

		// Read the payload STRAIGHT INTO the parameter's own storage: one
		// copy, queue to value, no scratch buffer and no compare.
		//
		// NO DEDUP, and that is the whole point of this arm. A blob parameter
		// arriving here is a STREAM, not a value - TIDE's rack-feedback
		// channel carries whole `ppc` messages this way, and Scope's display
		// frames likewise. The gate this replaces (setParameterBlob returning
		// null when the bytes matched) silently swallowed identical batches,
		// which is not a lost repaint but LOST MESSAGES. Measured 2026-08-25:
		// the inner rack's feedback settled into a repeating 12-byte message,
		// every batch compared equal, every batch was dropped, and the editor
		// stopped receiving anything at all - module lights frozen, blinking
		// LED dead. Same rule as the processor-side blob arm; see setPin's
		// Blob case in processor_holder.cpp, which learned it first.
		//
		// Dropping the compare also costs nothing to skip: a compare that can
		// never gate anything is pure memory bandwidth.
		auto* param = patchManager.getParameter(handle);
		std::vector<uint8_t>* value{};
		if (param)
		{
			// A parameter whose variant still holds a number (a spec whose
			// datatype disagrees with what the DSP sends) gets converted
			// rather than skipped - setBlob used to do this, and silently
			// discarding every message instead is far worse than a surprise.
			if (!std::holds_alternative<std::vector<uint8_t>>(param->value_))
				param->value_.emplace<std::vector<uint8_t>>();

			value = std::get_if<std::vector<uint8_t>>(&param->value_);
		}

		if (value)
		{
			value->resize(static_cast<size_t>(size));   // keeps high-water capacity
			if (size > 0)
				strm.Read(value->data(), static_cast<unsigned int>(size));
		}
		else if (size > 0)
		{
			// Unknown handle: the framing still requires consuming the
			// payload, or every later message is read out of alignment.
			std::vector<uint8_t> discard(static_cast<size_t>(size));
			strm.Read(discard.data(), static_cast<unsigned int>(size));
		}

		if (value)
		{
			constexpr int32_t voice{ 0 };

			notifyPluginController(param);

			// editors too.
			for (auto* gui : m_editors)
			{
				for (auto& pin : info->guiPins)
				{
					if (param->info->id != pin.parameterId)
						continue;

					switch (pin.parameterFieldType)
					{
					case gmpi::Field::Normalized:
					{
						assert(false); // non scalar type.
						const float valueNormalized{};
						gui->setPin(pin.id, 0, sizeof(float), reinterpret_cast<const uint8_t*>(&valueNormalized));
						gui->notifyPin(pin.id, voice);
					}
					break;

					case gmpi::Field::Value:
					{
						switch (pin.datatype)
						{
						case gmpi::PinDatatype::Blob:
						case gmpi::PinDatatype::String:
						{
							gui->setPin(pin.id, 0, static_cast<int32_t>(value->size()), value->data());
							gui->notifyPin(pin.id, voice);
						}
						break;
						default:
							assert(false); // unsupported type.
						}
						break;
					}
					break;

					default:
						assert(false); // unsupported
						break;
					}
				}
			}
		}

		return true;
	}
	break;
	};

	return false; // failed to consume message.
}

// Reads a <Preset> document into a parameter store: its stateful parameters, and defaults for
// the stateful, non-host-connect ones it omits. The inverse of writePresetXml, and for the same
// reason ONE function: the processor's PatchManager and the controller's ControllerPatchManager
// each had a reader of their own, "the same loop, copied", and the copies had drifted once
// already (one learned to dispatch on datatype, the other kept calling std::stod on a blob and
// aborted the host). Takes the map rather than either holder so neither side has to know the
// other exists.
//
// Returns false, having changed NOTHING, when the text holds no <Preset> element - said out
// loud rather than returned void, because a caller restoring from a file has no other way to
// find out its file was not one. (An empty <Preset/> is a preset, resets every stateful
// parameter, and returns true: that is how a revert-to-defaults is spelled.)
bool readPresetXml(std::unordered_map<int, GmpiParameter>& parameters, const std::string& xml)
{
	tinyxml2::XMLDocument doc;
	doc.Parse(xml.c_str());

	auto presetXml = doc.FirstChildElement("Preset");
	if (!presetXml)
		return false;

	// The plugin's 4-char code (pluginId), name and category are carried but not checked here
	// (TODO, as it always was); MIDI-learn attributes belong to the SynthEdit engine's own
	// preset and are not GMPI parameters.

	std::unordered_set<int32_t> parametersInPreset;

	for (auto ParamElement = presetXml->FirstChildElement("Param"); ParamElement; ParamElement = ParamElement->NextSiblingElement("Param"))
	{
		int paramHandle = -1;
		ParamElement->QueryIntAttribute("id", &paramHandle);
		assert(paramHandle != -1);

		auto it = parameters.find(paramHandle);
		if (it == parameters.end())
			continue; // ignore unrecognised parameters

		auto& param = it->second;

		// Filter exactly as writePresetXml does, or the pair is not a round trip. A non-stateful
		// parameter holds a value good for one run only - a raw pointer to a live object being
		// the case that matters - so a <Param> naming one came from a file written before that
		// rule existed, or from another tool, and taking it would overwrite what the plug-in's
		// controller published moments ago during init().
		if (!param.info->is_stateful)
			continue;

		parametersInPreset.insert(paramHandle);

		if (const auto v = ParamElement->Attribute("val"); v)
			param.setFromXml(v); // dispatches on the parameter's datatype: the one implementation both ends of the round trip share
	}

	// Parameters the preset omits return to their default - except host controls (tempo, song
	// position, time signature: the HOST's values, not the patch's) and non-stateful ones (see
	// above), neither of which a preset may revoke by simply not mentioning it.
	for (auto& [paramHandle, param] : parameters)
	{
		if (HostControls::None != param.info->hostConnect || !param.info->is_stateful)
			continue;

		if (parametersInPreset.find(paramHandle) == parametersInPreset.end())
			param.setToDefault();
	}

	return true;
}

bool gmpi_controller_holder::setPresetXmlFromDaw(const std::string& chunk)
{
	return readPresetXml(patchManager.parameters, chunk);
}

std::string writePresetXml(const std::unordered_map<int, GmpiParameter>& parameters)
{
	tinyxml2::XMLDocument doc;
	// TiXmlDeclaration* decl = new TiXmlDeclaration("1.0", "", "");
	doc.LinkEndChild(doc.NewDeclaration());

	auto element = doc.NewElement("Preset");
	doc.LinkEndChild(element);

#if 0 // TODO
	{
		char txt[20];
#if defined(_MSC_VER)
		sprintf_s(txt, "%08x", pluginId);
#else
		snprintf(txt, std::size(txt), "%08x", pluginId);
#endif
		element->SetAttribute("pluginId", txt);
	}

	if (!presetNameOverride.empty())
	{
		element->SetAttribute("name", presetNameOverride.c_str());
	}
	else if (!name.empty())
	{
		element->SetAttribute("name", name.c_str());
	}

	if (!category.empty())
		element->SetAttribute("category", category.c_str());
#endif

	for (const auto& [handle, parameter] : parameters)
	{
		// Non-stateful parameters must never be written. They exist to carry
		// live, session-only values - TIDE's 'controllerPtr' is a blob holding
		// a raw pointer - and restoring one from a file hands the plug-in a
		// dangling pointer from a previous run. Harmless while blobs
		// serialised as "0"; fatal once they round-trip properly.
		//
		// HOST CONTROLS ARE NOT FILTERED HERE, and that is a deliberate
		// omission rather than an oversight. Tempo, song position and the two
		// halves of the time signature are stateful, so they pass this test and
		// go into every document: a SawDemo session file carries id="-2",
		// "-3", "-6" and "-7", all zero, which is measured and not assumed.
		// It is noise in a standalone's user-visible session.xml - there is no
		// transport to have produced a value - but adding the filter would take
		// them out of the getState chunk every DAW wrapper hands its host, and
		// that is a change to the shared format rather than a tidy-up. Both
		// RESET passes do skip them, so nothing applies a stale one over a
		// value the host has published.
		if (!parameter.info->is_stateful)
			continue;

		auto paramElement = doc.NewElement("Param");
		element->LinkEndChild(paramElement);
		paramElement->SetAttribute("id", handle);

		//const int voice = 0;
		//auto& raw = parameter.rawValues_[voice];

		//const auto val = RawToUtf8B(parameter.dataType, raw.data(), raw.size());

		// valueReal() is the DOUBLE accessor, so a non-scalar written through
		// it becomes "0" with its bytes silently discarded - which is why
		// neither a blob nor a string ever survived a preset round-trip.
		//
		// STRING IS BASE64 TOO, spelled exactly as a Blob is. That costs a
		// readable session.xml and buys three things an XML attribute cannot
		// otherwise give it, because a String parameter is a byte vector and not
		// text:
		//
		//   an embedded NUL used to TRUNCATE the value, because SetAttribute
		//   takes a C string - and XML 1.0 cannot represent U+0000 at all, so
		//   escaping could never have fixed that one, only a byte encoding can;
		//
		//   a control character used to be written RAW. tinyxml2 hands it
		//   straight back, so a round trip through this library looked lossless,
		//   but 0x01 is not a legal XML 1.0 character and attribute-value
		//   normalisation flattens a literal tab or newline to a space, so the
		//   document was one a conformant reader may reject or alter;
		//
		//   bytes that are not valid UTF-8 used to reach the host verbatim.
		//   AU2_Wrapper::SaveState puts this document through
		//   CFStringCreateWithCString, which answers NULL to exactly that and
		//   then passes the NULL to CFDictionaryAddValue.
		//
		// One encoding, in the one writer every wrapper shares, answers all
		// three - and makes `val` pure ASCII, so the last of them cannot come
		// back at some other call site. Nothing that ever worked is lost: until
		// the commit before this one a String went out as valueReal()'s "0", so
		// no file in existence holds a String value this could fail to read.
		// GmpiParameter::setFromXml is the other half - change neither alone.
		switch (parameter.info->datatype)
		{
		case gmpi::PinDatatype::String:
		case gmpi::PinDatatype::Blob:
		{
			if (const auto* v = std::get_if<std::vector<uint8_t>>(&parameter.value_); v)
				paramElement->SetAttribute("val", gmpi::base64Encode(*v).c_str());
			else
				paramElement->SetAttribute("val", "");
		}
		break;

		default:
			paramElement->SetAttribute("val", gmpi::formatDouble(parameter.valueReal()).c_str()); // not SetAttribute(double): that follows LC_NUMERIC
			break;
		}

#if 0  // TODO??
		// MIDI learn.
		if (parameter->MidiAutomation != -1)
		{
			paramElement->SetAttribute("MIDI", parameter->MidiAutomation);

			if (!parameter->MidiAutomationSysex.empty())
				paramElement->SetAttribute("MIDI_SYSEX", WStringToUtf8(parameter->MidiAutomationSysex));
		}
#endif
	}

	tinyxml2::XMLPrinter printer;
	// printer.SetIndent(" ");
	doc.Accept(&printer);

	return printer.CStr();
}

std::string gmpi_controller_holder::getPresetXml() const
{
	return writePresetXml(patchManager.parameters);
}

void gmpi_controller_holder::notifyPluginController(GmpiParameter* param) const
{
	if (!pluginController || !param || !param->info)
		return;

	constexpr int32_t voice{};

	if (const auto* bytes = std::get_if<std::vector<uint8_t>>(&param->value_); bytes)
	{
		pluginController->setParameter(param->info->id, gmpi::Field::Value, voice, static_cast<int32_t>(bytes->size()), bytes->data());
	}
	else
	{
		const double value = param->valueReal();
		pluginController->setParameter(param->info->id, gmpi::Field::Value, voice, static_cast<int32_t>(sizeof(value)), reinterpret_cast<const uint8_t*>(&value));
	}
}

void gmpi_controller_holder::notifyControllerOfPreset(gmpi::api::IParameterObserver* pluginController) const
{
	if (!pluginController)
		return;

	constexpr int32_t voice{};

	for (const auto& [handle, param] : patchManager.parameters)
	{
		if (!param.info || !param.info->is_stateful)
			continue;

		if (const auto* bytes = std::get_if<std::vector<uint8_t>>(&param.value_); bytes)
		{
			pluginController->setParameter(
				param.info->id, gmpi::Field::Value, voice,
				static_cast<int32_t>(bytes->size()), bytes->data());
		}
		else
		{
			const double value = param.valueReal();
			pluginController->setParameter(
				param.info->id, gmpi::Field::Value, voice,
				static_cast<int32_t>(sizeof(value)),
				reinterpret_cast<const uint8_t*>(&value));
		}
	}
}


} // namespace hosting
} // namespace gmpi
