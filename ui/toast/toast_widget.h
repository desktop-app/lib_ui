// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/toast/toast.h"
#include "base/unique_qptr.h"
#include "ui/text/text.h"
#include "ui/rp_widget.h"
#include "ui/round_rect.h"

namespace Ui {
class BubbleSurface;
} // namespace Ui

namespace Ui::Toast::internal {

class Widget final : public RpWidget {
public:
	Widget(QWidget *parent, Config &&config);
	~Widget();

	// shownLevel=1 completely visible, shownLevel=0 completely invisible
	void setShownLevel(float64 shownLevel);
	void setShownScale(float64 shownScale); // never above 1

	void parentResized();

private:
	class Shade;

	void paintEvent(QPaintEvent *e) override;

	void updateGeometry();
	void updateShade();
	void paintBackground(QPainter &p);
	void paintToProxy();
	void disableChildrenPaintOnce();
	void toggleChildrenPaint(bool enable);
	void scheduleChildrenPaintRestore();

	const not_null<const style::Toast*> _st;
	const std::unique_ptr<BubbleSurface> _surface;
	base::unique_qptr<Shade> _shade;
	RoundRect _roundRect;
	RectPart _attach = RectPart::None;
	rpl::variable<int> _addToAttach;

	float64 _shownLevel = 0;
	float64 _shownScale = 1.;
	QImage _shownProxy;

	object_ptr<RpWidget> _content;
	Fn<void(float64)> _updateShownGeometry;

	bool _childrenPaintDisabled : 1 = false;
	bool _childrenPaintRestoreScheduled : 1 = false;
	bool _adaptive : 1 = false;

};

} // namespace Ui::Toast::internal
