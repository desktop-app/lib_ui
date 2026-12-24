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

// A text under that of a row.
struct RowAbout {
	TextWithEntities text;
	const style::font *font = nullptr;
	QPoint position;
	int width = 0;
	int height = 0;
	bool pale = false; // In the color of shortcuts.
};

// What a surface draws of a row. The row widget is empty over it or paints
// only what isn't here.
struct RowContent {
	const style::Menu *st = nullptr;
	const style::MenuSeparator *separator = nullptr; // Only a line then.
	const style::font *font = nullptr; // That of |st| if null.
	TextWithEntities text;
	RowAbout about;
	QString shortcut;
	const style::icon *icon = nullptr;
	const style::icon *iconOver = nullptr;
	RowSizes sizes;
	int textWidth = 0;
	bool submenu = false;
	bool enabled = false;
	bool plain = false; // Looks the same when selected.
	bool ripple = true;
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

	// The menu doesn't fill its background then: what the surface leaves
	// out, as round corners, shows what is under the menu.
	[[nodiscard]] virtual bool paintsBackground() const {
		return false;
	}

};

} // namespace Ui::Menu
