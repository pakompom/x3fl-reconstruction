#pragma once

#include "presentation/cockpit/cockpit_state.hpp"
#include "sector_state.hpp"

namespace x3fl::save {

using presentation::Cockpit;
using presentation::InstrumentBody;
using InstrumentState = presentation::InstrumentManager;

class InstrumentSaveHost : public SectorSaveHost {
public:
    virtual std::int32_t openFont(std::string_view name, int width, int height, unsigned flags,
                                  bool preload) = 0;

    virtual void constructForLoad(Cockpit&) {}

    virtual void resetTargetOverlay(Cockpit& cockpit) = 0;
};

bool writeInstruments(Writer&, InstrumentState&, InstrumentSaveHost&);
bool readInstruments(Reader&, InstrumentState&, const SectorState&, SceneState&, InstrumentSaveHost&);

} // namespace x3fl::save
