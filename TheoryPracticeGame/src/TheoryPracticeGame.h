// TheoryPracticeGame.h — three-zone theory practice game (chords, scales,
// progressions) with guitar fretboard and 12-key piano display.
#pragma once
#include "IGame.h"
#include "IMusicEngine.h"
#include <memory>
#include <string>
#include <vector>
#include <chrono>
#include <mutex>

class TheoryDatabase;
class IGraphicsInfo;

class TheoryPracticeGame : public IGame {
public:
    TheoryPracticeGame();
    ~TheoryPracticeGame() override;

    bool init(const std::map<std::string, std::string>& params) override;
    void shutdown() override;
    const char* name() const override { return "Theory Practice"; }
    std::string defaultMusicEngine() const override { return "SoundFontEngine"; }
    bool hidesOtherScreens() const override { return true; }

    void setNoteSink(NoteSink sink) override;
    void setActiveEngine(IMusicEngine* engine) override;
    void setGraphicsInfo(IGraphicsInfo* gi) override;
    void tick() override;
    // The window can be closed with its own X: visible only while it is really open.
    bool isUIVisible() const override;

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    class Panel;
    std::unique_ptr<Panel> m_panel;
    std::unique_ptr<TheoryDatabase> m_db;

    NoteSink m_noteSink;

    IMusicEngine* m_engine = nullptr;
    IGraphicsInfo* m_graphicsInfo = nullptr;
    uint64_t m_lastGraphicsSeq = 0;

    struct ExternalNote { std::string name; bool isOn; };
    std::vector<ExternalNote> m_externalQueue;
    std::mutex m_externalMutex;

    friend class Panel;
};