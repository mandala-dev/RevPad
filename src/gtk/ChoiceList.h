#pragma once

#include <gtk/gtk.h>
#include <string>
#include <vector>

struct ChoiceRow { std::string title, detail; };

int chooseRow(GtkWindow* parent, const char* title, const char* prompt, const char* accept,
              const std::vector<ChoiceRow>& rows, int initial = 0);

void showSwitchList(GtkWindow* parent, const std::vector<ChoiceRow>& options);
