// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/basic_types.h"

#include <QtGui/QPainter>

namespace Ui {

void DrawTextLeft(
	QPainter &p,
	int x,
	int y,
	int outerWidth,
	const QString &text,
	int textWidth = -1);
void DrawTextRight(
	QPainter &p,
	int x,
	int y,
	int outerWidth,
	const QString &text,
	int textWidth = -1);
void DrawPixmapLeft(
	QPainter &p,
	int x,
	int y,
	int outerWidth,
	const QPixmap &pixmap);
void DrawPixmapLeft(
	QPainter &p,
	QPoint position,
	int outerWidth,
	const QPixmap &pixmap);
void DrawPixmapLeft(
	QPainter &p,
	QRect target,
	int outerWidth,
	const QPixmap &pixmap,
	QRect source);
void DrawPixmapRight(
	QPainter &p,
	int x,
	int y,
	int outerWidth,
	const QPixmap &pixmap);

} // namespace Ui

class PainterHighQualityEnabler {
public:
	PainterHighQualityEnabler(QPainter &p) : _painter(p) {
		static constexpr QPainter::RenderHint Hints[] = {
			QPainter::Antialiasing,
			QPainter::SmoothPixmapTransform,
			QPainter::TextAntialiasing
		};

		const auto hints = _painter.renderHints();
		for (const auto hint : Hints) {
			if (!(hints & hint)) {
				_hints |= hint;
			}
		}
		if (_hints) {
			_painter.setRenderHints(_hints);
		}
	}

	PainterHighQualityEnabler(
		const PainterHighQualityEnabler &other) = delete;
	PainterHighQualityEnabler &operator=(
		const PainterHighQualityEnabler &other) = delete;

	~PainterHighQualityEnabler() {
		if (_hints && _painter.isActive()) {
			_painter.setRenderHints(_hints, false);
		}
	}

private:
	QPainter &_painter;
	QPainter::RenderHints _hints;

};

class ScopedPainterOpacity {
public:
	ScopedPainterOpacity(QPainter &p, float64 nowOpacity)
	: _painter(p)
	, _wasOpacity(p.opacity()) {
		if (_wasOpacity != nowOpacity) {
			_painter.setOpacity(nowOpacity);
		}
	}

	ScopedPainterOpacity(
		const ScopedPainterOpacity &other) = delete;
	ScopedPainterOpacity &operator=(
		const ScopedPainterOpacity &other) = delete;

	~ScopedPainterOpacity() {
		if (_painter.isActive()) {
			_painter.setOpacity(_wasOpacity);
		}
	}

private:
	QPainter &_painter;
	const float64 _wasOpacity;

};
