// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/text/text_entity.h"
#include "ui/widgets/menu/menu_common.h"

namespace style {
struct Menu;
struct MenuSeparator;
} // namespace style

namespace Ui::Menu {

// What a surface draws of a row, the row widget is empty over it.
struct RowContent {
	const style::Menu *st = nullptr;
	const style::MenuSeparator *separator = nullptr; // Only a line then.
	TextWithEntities text;
	QString shortcut;
	const style::icon *icon = nullptr;
	const style::icon *iconOver = nullptr;
	RowSizes sizes;
	int textWidth = 0;
	bool submenu = false;
	bool enabled = false;
};

// The background of a menu and its rows, drawn by one widget under them.
class Surface {
public:
	virtual ~Surface() = default;

	// Rows were added, removed, moved or show something else.
	virtual void rowsChanged() = 0;
	virtual void selectionChanged() = 0;

	// Called before the menu is painted, also when it is grabbed.
	virtual void flush() = 0;

};

} // namespace Ui::Menu
