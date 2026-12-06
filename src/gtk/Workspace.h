#pragma once

#include <gtk/gtk.h>

using OpenWorkspaceFile = void (*)(GtkApplication*, GFile*);

GtkWidget* createWorkspace(GtkApplication* app, OpenWorkspaceFile open);
void setWorkspaceFolder(GtkWidget* pane, GFile* directory, bool remember = true);
GFile* workspaceFolder(GtkWidget* pane);
void pollWorkspaceStatus(GtkWidget* pane);
void refreshWorkspaceStatus(GtkWidget* pane);
void navigateWorkspaceChange(GtkWidget* pane, GFile* current, bool previous);
void revealWorkspaceFile(GtkWidget* pane, GFile* file);
