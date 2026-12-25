// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/rect_part.h"
#include "ui/style/style_core_types.h"

namespace style {
struct Tooltip;
struct ImportantTooltip;
struct Toast;
struct BoxShadow;
} // namespace style

namespace Ui {

enum class BubbleKind {
	Tooltip,
	Important,
	Toast,
};

struct BubbleSizes {
	style::margins padding;
	int radius = 0;

	// The shade of a tooltip or a toast that a surface draws, none by default.
	int shadowBlur = 0;
	int shadowTop = 0;
	int shadowPercent = 0;

	friend inline bool operator==(
		const BubbleSizes &,
		const BubbleSizes &) = default;
};

[[nodiscard]] style::BoxShadow BubbleShadow(const BubbleSizes &sizes);

// One of the styles is set, it says what kind of a bubble that is.
struct BubbleContent {
	const style::Tooltip *tooltip = nullptr;
	const style::ImportantTooltip *important = nullptr;
	const style::Toast *toast = nullptr;
	BubbleSizes sizes;
	QRect inner;
	QString text; // Only of a tooltip, others have a widget for it.
	int lines = 0;
	RectPart arrowSide = RectPart::None;
	int arrowLeft = 0;

	friend inline bool operator==(
		const BubbleContent &,
		const BubbleContent &) = default;
};

// What is drawn under the content of a tooltip or a toast.
class BubbleSurface {
public:
	virtual ~BubbleSurface() = default;

	virtual void show(const BubbleContent &content) = 0;

};

} // namespace Ui
