#pragma once

namespace TestBridge {

// Opt-in localhost TCP control bridge for deterministic E2E tests.
// Completely inactive unless NEURO_FNV_E2E_PORT is set to a valid TCP port (1..65535).
void Initialize();
void Update();
void OnPostLoadGame(bool succeeded);
void Shutdown();

bool IsActive();

} // namespace TestBridge
