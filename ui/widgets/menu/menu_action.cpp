// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/menu/menu_action.h"

#include "base/invoke_queued.h"
#include "ui/effects/ripple_animation.h"
#include "ui/widgets/menu/menu_surface.h"
#include "ui/integration.h"
#include "ui/painter.h"

#include <QAction>
#include <QtGui/QtEvents>

namespace Ui::Menu {
namespace {

[[nodiscard]] TextWithEntities ParseMenuItem(const QString &text) {
	auto result = TextWithEntities();
	result.text.reserve(text.size());
	auto afterAmpersand = false;
	for (const auto &ch : text) {
		if (afterAmpersand) {
			afterAmpersand = false;
			if (ch == '&') {
				result.text.append(ch);
			} else {
				result.entities.append(EntityInText{
					EntityType::Underline,
					int(result.text.size()),
					1 });
				result.text.append(ch);
			}
		} else if (ch == '&') {
			afterAmpersand = true;
		} else {
			result.text.append(ch);
		}
	}
	return result;
}

TextParseOptions MenuTextOptions = {
	TextParseLinks | TextParseMarkdown, // flags
	0, // maxw
	0, // maxh
	Qt::LayoutDirectionAuto, // dir
};

} // namespace

Action::Action(
	not_null<Menu*> parent,
	const style::Menu &st,
	const QString &text,
	Fn<void()> callback,
	const style::icon *icon,
	const style::icon *iconOver)
: ItemBase(parent, st)
, _queuedCallback(callback
	? std::make_shared<Fn<void()>>(std::move(callback))
	: nullptr)
, _st(st)
, _sizes(Integration::Instance().menuRowSizes(st, st.separator))
, _icon(icon)
, _iconOver(iconOver)
, _height(_sizes.padding.top()
	+ _st.itemStyle.font->height
	+ _sizes.padding.bottom()) {
	setAcceptBoth(true);

	fitToMenuWidth();
	setText(text);
	setPointerCursor(isEnabled());

	enableMouseSelecting();
}

void Action::invokeHandler() {
	if (_queuedCallback) {
		InvokeQueued(this, [callback = _queuedCallback] { (*callback)(); });
	}
	ItemBase::invokeHandler();
}

void Action::setHasSubmenu(bool value) {
	if (hasSubmenu() != value) {
		ItemBase::setHasSubmenu(value);
		updateTextWidth();
	}
}

int Action::accessibilityChildCount() const {
	return hasSubmenu() ? 1 : -1;
}

QAccessible::Role Action::accessibilityChildRole() const {
	return QAccessible::PopupMenu;
}

QAccessible::State Action::accessibilityChildState(int index) const {
	QAccessible::State state;
	state.invisible = 1;
	return state;
}

void Action::paintEvent(QPaintEvent *e) {
	if (drawnBelow()) {
		return;
	}
	auto p = QPainter(this);
	paint(p);
}

void Action::paintBackground(QPainter &p, bool selected) {
	if (selected && _st.itemBgOver->c.alpha() < 255) {
		p.fillRect(0, 0, width(), _height, _st.itemBg);
	}
	p.fillRect(
		QRect(0, 0, width(), _height),
		selected ? _st.itemBgOver : _st.itemBg);
}

void Action::paintText(QPainter &p) {
	_text.drawLeftElided(
		p,
		_sizes.padding.left(),
		_sizes.padding.top(),
		_textWidth,
		width());
}

std::optional<RowContent> Action::rowContent() const {
	return RowContent{
		.st = &_st,
		.text = _marked,
		.shortcut = hasSubmenu() ? QString() : _shortcut,
		.icon = _icon,
		.iconOver = _iconOver,
		.sizes = _sizes,
		.textWidth = _textWidth,
		.submenu = hasSubmenu(),
		.enabled = isEnabled(),
	};
}

void Action::paintLabel(QPainter &p, QPoint position) {
	p.setPen(isSelected()
		? _st.itemFgOver
		: isEnabled()
		? _st.itemFg
		: _st.itemFgDisabled);
	_text.drawLeftElided(
		p,
		position.x(),
		position.y(),
		_textWidth,
		position.x() + _textWidth);
}

void Action::paint(QPainter &p) {
	const auto enabled = isEnabled();
	const auto selected = isSelected();
	paintBackground(p, selected);
	if (enabled) {
		RippleButton::paintRipple(p, 0, 0);
	}
	if (const auto icon = (selected ? _iconOver : _icon)) {
		icon->paint(p, _sizes.iconPosition, width());
	}
	p.setPen(selected ? _st.itemFgOver : (enabled ? _st.itemFg : _st.itemFgDisabled));
	paintText(p);
	if (hasSubmenu()) {
		const auto skip = _sizes.rightSkip;
		const auto left = width() - skip - _st.arrow.width();
		const auto top = (_height - _st.arrow.height()) / 2;
		if (enabled) {
			_st.arrow.paint(p, left, top, width());
		} else {
			_st.arrow.paint(
				p,
				left,
				top,
				width(),
				_st.itemFgDisabled->c);
		}
	} else if (!_shortcut.isEmpty()) {
		p.setPen(selected
			? _st.itemFgShortcutOver
			: (enabled ? _st.itemFgShortcut : _st.itemFgShortcutDisabled));
		Ui::DrawTextRight(
			p,
			_sizes.padding.right(),
			_sizes.padding.top(),
			width(),
			_shortcut);
	}
}

void Action::setText(const QString &value) {
	if (value == text()) {
		return;
	}
	ItemBase::setText(value);
	const auto actionTextParts = value.split('\t');
	const auto actionText = actionTextParts.empty()
		? QString()
		: actionTextParts[0];
	const auto actionShortcut = (actionTextParts.size() > 1)
		? actionTextParts[1]
		: QString();
	setMarkedText(ParseMenuItem(actionText), actionShortcut);
}

void Action::setMarkedText(
		TextWithEntities text,
		QString shortcut,
		const Text::MarkedContext &context) {
	_text.setMarkedText(_st.itemStyle, text, MenuTextOptions, context);
	_marked = std::move(text);
	_shortcut = std::move(shortcut);
	updateTextWidth();
}

void Action::updateTextWidth() {
	const auto textWidth = _text.maxWidth();
	const auto &padding = _sizes.padding;

	const auto additionalWidth = hasSubmenu()
		? (_sizes.rightSkip + _st.arrow.width())
		: (!_shortcut.isEmpty())
		? (_sizes.rightSkip + _st.itemStyle.font->width(_shortcut))
		: 0;
	const auto goodWidth = padding.left()
		+ textWidth
		+ additionalWidth
		+ padding.right();

	const auto w = std::clamp(goodWidth, _sizes.widthMin, _sizes.widthMax);
	_textWidth = w - (goodWidth - textWidth);
	setMinWidth(w);
	contentChanged();
}

const style::Menu &Action::st() const {
	return _st;
}

const RowSizes &Action::sizes() const {
	return _sizes;
}

void Action::changeEvent(QEvent *e) {
	ItemBase::changeEvent(e);
	if (e->type() == QEvent::EnabledChange) {
		setPointerCursor(isEnabled());
		update();
	}
}

QPoint Action::prepareRippleStartPosition() const {
	return mapFromGlobal(QCursor::pos());
}

QImage Action::prepareRippleMask() const {
	return Ui::RippleAnimation::RectMask(size());
}

int Action::contentHeight() const {
	return _height;
}

void Action::handleKeyPress(not_null<QKeyEvent*> e) {
	if (!isSelected()) {
		return;
	}
	const auto key = e->key();
	if (key == Qt::Key_Enter
		|| key == Qt::Key_Return
		|| key == Qt::Key_Space) {
		setClicked(TriggeredSource::Keyboard);
		return;
	}
}

void Action::setIcon(
		const style::icon *icon,
		const style::icon *iconOver) {
	_icon = icon;
	_iconOver = iconOver ? iconOver : icon;
	contentChanged();
}

ImportedAction::ImportedAction(
	not_null<Menu*> parent,
	const style::Menu &st,
	not_null<QAction*> action)
: Action(parent, st, action->text(), nullptr, nullptr, nullptr)
, _action(action) {
	const auto sync = [=] {
		setText(action->text());
		setEnabled(action->isEnabled());
		setCheckable(action->isCheckable());
		setChecked(action->isChecked());
	};
	sync();
	connect(action, &QAction::changed, this, sync);
	connect(action, &QAction::triggered, this, [=] { invokeHandler(); });
}

void ImportedAction::trigger() {
	if (isEnabled()) {
		_action->trigger();
	}
}

} // namespace Ui::Menu
