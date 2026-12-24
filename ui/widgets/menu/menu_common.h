// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/style/style_core_types.h"

namespace Ui::Menu {

class ItemBase;

enum class TriggeredSource {
	Mouse,
	Keyboard,
};

// The sizes of plain rows and separators, those of their styles unless the
// app has others.
struct RowSizes {
	style::margins padding;
	style::margins separator;
	int separatorWidth = 0;
	int rightSkip = 0;
	QPoint iconPosition;
	int widthMin = 0;
	int widthMax = 0;
};
struct FrameSizes {
	style::margins padding;
	int radius = 0;

	// From the place beside the menu, where the first row of a submenu is
	// level with the row that opens it. Mirrored on the other side.
	QPoint submenuShift;
};

struct CallbackData {
	ItemBase *action = nullptr;
	int actionTop = 0;
	TriggeredSource source;
	int index = 0;
	bool selected = false;
	bool preventClose = false;
};

} // namespace Ui::Menu
