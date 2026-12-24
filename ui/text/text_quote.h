// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "base/basic_types.h"

#include <QtGui/QImage>

#include <array>

class QPainter;

namespace style {
struct QuoteStyle;
} // namespace style

namespace Ui::Text {

constexpr auto kMaxQuoteOutlines = 3;

struct QuotePaintCache {
	QImage corners;
	QImage outline;
	QImage expand;
	QImage collapse;
	mutable QImage bottomCorner;
	mutable QImage bottomRounding;
	mutable QImage collapsedLine;

	std::array<QColor, kMaxQuoteOutlines> outlinesCached;
	QColor headerCached;
	QColor bgCached;
	QColor iconCached;

	std::array<QColor, kMaxQuoteOutlines> outlines;
	QColor header;
	QColor headerFg;
	QColor bg;
	QColor icon;
};

void ValidateQuotePaintCache(
	QuotePaintCache &cache,
	const style::QuoteStyle &st);

struct SkipBlockPaintParts {
	uint32 skippedTop : 29 = 0;
	uint32 skipBottom : 1 = 0;
	uint32 expandIcon : 1 = 0;
	uint32 collapseIcon : 1 = 0;
};
void FillQuotePaint(
	QPainter &p,
	QRect rect,
	const QuotePaintCache &cache,
	const style::QuoteStyle &st,
	SkipBlockPaintParts parts = {});

} // namespace Ui::Text
