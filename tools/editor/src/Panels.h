// Live Editor 각 기능 패널 그리기 함수 선언
#pragma once

class LiveClient;

void drawPerfPanel(LiveClient& client);
void drawRenderDebugPanel(LiveClient& client);
void drawParamsPanel(LiveClient& client);
void drawCurvesPanel(LiveClient& client);
void drawEntitiesPanel(LiveClient& client);
void drawBtPanel(LiveClient& client);
void drawMapPanel(LiveClient& client);
void drawBuildPanel(LiveClient& client);

// "아레나 재컴파일" (BuildPanel.cpp): save pending edits, ask the game to quit (quit_game), rebuild
// ChaosTankArena with MSBuild on a worker thread and relaunch it on success.
void requestArenaRecompile(LiveClient& client);
// Menu bar button plus a short status text for the recompile job.
void drawRecompileMenuItem(LiveClient& client);
// Cancels a running job and joins its worker thread. Call once before exit.
void shutdownBuildPanel();

// Pending-edit hooks used by the recompile flow. They write the files without sending reload commands
// and return false only when a write failed.
bool mapPanelSavePending();
bool btPanelSavePending();
