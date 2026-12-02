// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

namespace Ui::Menu {

class ItemBase;

enum class TriggeredSource {
	Mouse,
	Keyboard,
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
