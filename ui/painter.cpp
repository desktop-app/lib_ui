// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/painter.h"

#include "ui/style/style_core_direction.h"
#include "ui/style/style_core_font.h"

#include <QtGui/QPixmap>

namespace Ui {
namespace {

void DrawText(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QString &text,
		int textWidth,
		bool fromRight) {
	const auto metrics = p.fontMetrics();
	if (fromRight) {
		if (textWidth < 0) {
			textWidth = metrics.horizontalAdvance(text);
		}
		x = outerWidth - x - textWidth;
	}
	const auto adjusted = style::FindAdjustResult(p.font());
	const auto ascent = adjusted ? adjusted->iascent : metrics.ascent();
	p.drawText(x, y + ascent, text);
}

void DrawPixmap(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QPixmap &pixmap,
		bool fromRight) {
	if (fromRight) {
		x = int(outerWidth - x - pixmap.width() / pixmap.devicePixelRatio());
	}
	p.drawPixmap(x, y, pixmap);
}

} // namespace

void DrawTextLeft(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QString &text,
		int textWidth) {
	DrawText(p, x, y, outerWidth, text, textWidth, style::RightToLeft());
}

void DrawTextRight(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QString &text,
		int textWidth) {
	DrawText(p, x, y, outerWidth, text, textWidth, !style::RightToLeft());
}

void DrawPixmapLeft(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QPixmap &pixmap) {
	DrawPixmap(p, x, y, outerWidth, pixmap, style::RightToLeft());
}

void DrawPixmapLeft(
		QPainter &p,
		QPoint position,
		int outerWidth,
		const QPixmap &pixmap) {
	DrawPixmapLeft(p, position.x(), position.y(), outerWidth, pixmap);
}

void DrawPixmapLeft(
		QPainter &p,
		QRect target,
		int outerWidth,
		const QPixmap &pixmap,
		QRect source) {
	p.drawPixmap(style::rtlrect(target, outerWidth), pixmap, source);
}

void DrawPixmapRight(
		QPainter &p,
		int x,
		int y,
		int outerWidth,
		const QPixmap &pixmap) {
	DrawPixmap(p, x, y, outerWidth, pixmap, !style::RightToLeft());
}

} // namespace Ui
