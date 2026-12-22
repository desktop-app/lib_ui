// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/menu/menu_separator.h"

#include "ui/widgets/menu/menu_surface.h"
#include "ui/integration.h"

#include "styles/style_widgets.h"

#include <QtGui/QPainter>

namespace Ui::Menu {

Separator::Separator(
	not_null<Menu*> parent,
	const style::Menu &st,
	const style::MenuSeparator &separator)
: ItemBase(parent, st)
, _st(st)
, _separator(separator)
, _sizes(Integration::Instance().menuRowSizes(st, separator))
, _fg(separator.fg)
, _bg(st.itemBg)
, _height(_sizes.separator.top()
	+ _sizes.separatorWidth
	+ _sizes.separator.bottom()) {
	setEnabled(false);
	fitToMenuWidth();
	paintRequest(
	) | rpl::on_next([=] {
		if (drawnBelow()) {
			return;
		}
		auto p = QPainter(this);

		p.fillRect(0, 0, width(), _height, _bg);
		p.fillRect(
			_sizes.separator.left(),
			_sizes.separator.top(),
			width() - _sizes.separator.left() - _sizes.separator.right(),
			_sizes.separatorWidth,
			_fg);
	}, lifetime());
}

bool Separator::isSeparator() const {
	return true;
}

bool Separator::isEnabled() const {
	return false;
}

std::optional<RowContent> Separator::rowContent() const {
	return RowContent{
		.st = &_st,
		.separator = &_separator,
		.sizes = _sizes,
	};
}

int Separator::contentHeight() const {
	return _height;
}

} // namespace Ui::Menu
