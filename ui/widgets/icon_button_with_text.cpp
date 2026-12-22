// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/icon_button_with_text.h"

#include <QtGui/QFontMetricsF>

namespace Ui {
namespace {

[[nodiscard]] QString WithoutSpaces(const QString &text) {
	auto result = QString();
	result.reserve(text.size());
	for (const auto &ch : text) {
		if (!ch.isSpace()) {
			result.append(ch);
		}
	}
	return result;
}

} // namespace

IconButtonWithText::IconButtonWithText(
	not_null<RpWidget*> parent,
	const style::IconButtonWithText &st)
: IconButton(parent, st.iconButton)
, _st(st) {
}

IconButtonWithText::Fitted IconButtonWithText::fitted(
		int width,
		int height) const {
	const auto &font = _st.font;
	const auto measure = [](const style::font &f, const QString &text) {
		const auto ink = QFontMetricsF(f->f).tightBoundingRect(text);
		return Fitted{ f, text, ink };
	};
	const auto fits = [&](const Fitted &result) {
		return (result.ink.width() <= width)
			&& (result.ink.height() <= height);
	};
	const auto min = _st.minFontSize;
	if (min <= 0) {
		return measure(font, _text);
	}
	const auto compact = WithoutSpaces(_text);
	for (auto pixels = font->size(); pixels > min; --pixels) {
		const auto smaller = (pixels == font->size())
			? font
			: style::font(pixels, font->flags(), font->family());
		for (const auto &text : { _text, compact }) {
			if (auto result = measure(smaller, text); fits(result)) {
				return result;
			}
		}
	}
	return measure(style::font(min, font->flags(), font->family()), compact);
}

void IconButtonWithText::paintEvent(QPaintEvent *e) {
	IconButton::paintEvent(e);

	const auto r = rect() - _st.textPadding;
	const auto overIconOpacity = IconButton::iconOverOpacity();

	const auto inkTop = std::max(r.y(), _st.textInkTop);
	const auto text = fitted(r.width(), r.y() + r.height() - inkTop);
	const auto align = _st.textAlign;
	const auto x = (align & Qt::AlignLeft)
		? (r.x() - text.ink.left())
		: (align & Qt::AlignRight)
		? (r.x() + r.width() - text.ink.right())
		: (r.x() + (r.width() - text.ink.width()) / 2. - text.ink.left());
	const auto y = std::max(
		r.y() + (r.height() - text.ink.height()) / 2.,
		float64(inkTop)) - text.ink.top();
	const auto position = QPointF(x, y);

	auto p = QPainter(this);
	p.setFont(text.font);
	p.setPen((overIconOpacity == 1.) ? _st.textFgOver : _st.textFg);
	p.drawText(position, text.text);

	if (overIconOpacity > 0. && overIconOpacity < 1.) {
		p.setPen(_st.textFgOver);
		p.setOpacity(overIconOpacity);
		p.drawText(position, text.text);
	}
}

void IconButtonWithText::setText(const QString &text) {
	if (_text != text) {
		_text = text;
		accessibilityNameChanged();
		update();
	}
}

} // namespace Ui
