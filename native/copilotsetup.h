#pragma once

class CopilotProvider;
class QSettings;
class QWidget;

bool runCopilotSetup(CopilotProvider &provider, QSettings &settings, bool connected, QWidget *parent);
