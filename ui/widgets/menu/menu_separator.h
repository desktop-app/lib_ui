// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/widgets/menu/menu_item_base.h"

namespace style {
struct Menu;
struct MenuSeparator;
} // namespace style

namespace Ui::Menu {

class Separator : public ItemBase {
public:
	Separator(
		not_null<Menu*> parent,
		const style::Menu &st,
		const style::MenuSeparator &separator);

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::Separator;
	}

	bool isSeparator() const override;
	bool isEnabled() const override;
	std::optional<RowContent> rowContent() const override;

protected:
	int contentHeight() const override;

private:
	const style::Menu &_st;
	const style::MenuSeparator &_separator;
	const RowSizes _sizes;
	const style::color &_fg;
	const style::color &_bg;
	const int _height;

};

} // namespace Ui::Menu
