// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/text/text.h"
#include "ui/widgets/menu/menu_item_base.h"
#include "styles/style_widgets.h"

#include <QtGui/QColor>
#include <QtGui/QPainter>
#include <QtCore/QRect>

class Painter;

namespace Ui::Menu {

class Action : public ItemBase {
public:
	Action(
		not_null<Menu*> parent,
		const style::Menu &st,
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon,
		const style::icon *iconOver);

	QAccessible::Role accessibilityRole() override {
		return QAccessible::MenuItem;
	}
	QString accessibilityName() override {
		return text();
	}
	int accessibilityChildCount() const override;
	QAccessible::Role accessibilityChildRole() const override;
	QAccessible::State accessibilityChildState(int index) const override;

	[[nodiscard]] const style::Menu &st() const;

	void setText(const QString &text) override;
	void setHasSubmenu(bool value) override;

	void handleKeyPress(not_null<QKeyEvent*> e) override;

	void setIcon(
		const style::icon *icon,
		const style::icon *iconOver = nullptr);
	void setIconPainter(
		Fn<bool(QPainter &, QRect, QColor)> painter,
		rpl::producer<> changes = {});

	void setMarkedText(
		TextWithEntities text,
		QString shortcut,
		const Text::MarkedContext &context = {});

protected:
	void invokeHandler() override;
	void paintEvent(QPaintEvent *e) override;
	QPoint prepareRippleStartPosition() const override;
	QImage prepareRippleMask() const override;

	int contentHeight() const override;

	void paintBackground(QPainter &p, bool selected);
	void paintText(Painter &p);

private:
	void updateTextWidth();
	void changeEvent(QEvent *e) override;
	void paint(Painter &p);

	std::shared_ptr<Fn<void()>> _queuedCallback;
	Text::String _text;
	QString _shortcut;
	const style::Menu &_st;
	const style::icon *_icon;
	const style::icon *_iconOver;
	Fn<bool(QPainter &, QRect, QColor)> _iconPainter;
	rpl::lifetime _iconPainterLifetime;
//	std::unique_ptr<ToggleView> _toggle;
	int _textWidth = 0;
	const int _height;

};

class ImportedAction final : public Action {
public:
	ImportedAction(
		not_null<Menu*> parent,
		const style::Menu &st,
		not_null<QAction*> action);

	void trigger() override;

private:
	const not_null<QAction*> _action;

};

} // namespace Ui::Menu
