#pragma once
#include <gtk/gtk.h>

GtkWidget* createRibbon(GtkWindow* frame);
void registerShortcuts(GtkApplication* app);
void chooseCommand(GtkWindow* parent);
void showConfiguration(GtkWindow* parent);
