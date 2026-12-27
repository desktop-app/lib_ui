// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/widgets/buttons.h"
#include "ui/widgets/menu/menu.h"
#include "ui/widgets/menu/menu_common.h"
#include "styles/style_widgets.h"

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Ui::Menu {

class Menu;
struct RowContent;

class ItemBase : public RippleButton {
public:
	ItemBase(not_null<Menu*> parent, const style::Menu &st);

	Qt::FocusPolicy accessibilityFocusPolicy() override {
		return Qt::ClickFocus;
	}

	TriggeredSource lastTriggeredSource() const;

	rpl::producer<CallbackData> selects();
	void setSelected(
		bool selected,
		TriggeredSource source = TriggeredSource::Mouse);
	bool isSelected() const;

	int index() const;
	void setIndex(int index);

	void setClicked(TriggeredSource source = TriggeredSource::Mouse);

	rpl::producer<CallbackData> clicks();

	void setActionTriggered(Fn<void()> callback);
	void setClickedCallback(Fn<void()> callback) = delete;

	void setPreventClose(bool prevent);
	bool preventClose() const;

	rpl::producer<int> minWidthValue() const;
	int minWidth() const;
	void setMinWidth(int w);

	virtual void handleKeyPress(not_null<QKeyEvent*> e) {
	}

	[[nodiscard]] virtual bool isEnabled() const;
	[[nodiscard]] virtual bool isSeparator() const;

	[[nodiscard]] const QString &text() const;
	virtual void setText(const QString &text);
	[[nodiscard]] bool hasSubmenu() const;
	virtual void setHasSubmenu(bool value);
	void setSubmenu(PopupMenu *submenu);
	std::vector<not_null<QWidget*>> accessibilityChildWidgets() const override;

	[[nodiscard]] bool isCheckable() const;
	[[nodiscard]] bool isChecked() const;
	void setCheckable(bool checkable);
	void setChecked(bool checked);
	AccessibilityState accessibilityState() const override;
	QStringList accessibilityActionNames() override;
	void accessibilityDoAction(const QString &name) override;

	// What a surface of the menu draws, nothing for a row that paints itself.
	[[nodiscard]] virtual std::optional<RowContent> rowContent() const;

	// What a surface can't draw of a row, as a photo. It asks for this then
	// and the widget of the row paints nothing, if it paintsPictures().
	[[nodiscard]] virtual bool hasPicture() const;
	virtual void paintPicture(QPainter &p);

	// Children that a surface draws have to stop painting. Rows are made
	// before the surface of their menu, those put in later get this too.
	virtual void surfaceCreated();

	virtual void trigger();

	virtual void finishAnimating();
	void clearState() override;

protected:
	bool eventHook(QEvent *e) override;

	virtual void invokeHandler();
	virtual void checkStateChanged() {
	}

	void fitToMenuWidth();
	void paintRowBackground(
		QPainter &p,
		const style::Menu &st,
		bool selected) const;

	[[nodiscard]] bool drawnBelow() const;
	void contentChanged();

	void enableMouseSelecting();
	void enableMouseSelecting(not_null<RpWidget*> widget);

	virtual int contentHeight() const = 0;

	void keyPressEvent(QKeyEvent *e) override;
	void keyReleaseEvent(QKeyEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	QString _label;
	QPointer<PopupMenu> _submenu;
	bool _hasSubmenu = false;
	bool _checkable = false;
	bool _checked = false;
	int _index = -1;
	Qt::MouseButtons _secondaryButtons;

	rpl::variable<bool> _selected = false;
	rpl::event_stream<> _clicks;

	rpl::variable<int> _minWidth = 0;

	TriggeredSource _lastTriggeredSource = TriggeredSource::Mouse;

	bool _preventClose = false;

	std::shared_ptr<Fn<void()>> _triggered;

	Menu *_menu = nullptr;

};

} // namespace Ui::Menu
