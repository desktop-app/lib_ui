// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/field_document.h"

#include <QtGui/QInputMethodEvent>
#include <QtGui/QTextBlock>
#include <QtGui/QTextLayout>

namespace Ui {
namespace {

[[nodiscard]] QString Composition(const QTextCursor &cursor) {
	return cursor.block().layout()->preeditAreaText();
}

} // namespace

bool FieldDocument::commitInputMethod(
		not_null<QInputMethodEvent*> e,
		Fn<void(not_null<QInputMethodEvent*>)> forward) {
	auto removal = _owner->textCursor();
	if (removal.isNull()) {
		return false;
	}
	const auto commit = e->commitString();
	const auto attributes = e->attributes();
	const auto replacing = !commit.isEmpty() || e->replacementLength();
	const auto getting = !commit.isEmpty()
		|| (e->preeditString() != Composition(_owner->textCursor()))
		|| (e->replacementLength() > 0);
	const auto removing = removal.hasSelection();
	if (!getting || (!removing && !replacing)) {
		return false;
	}
	const auto alive = base::make_weak(this);
	auto open = removing;
	if (removing) {
		removal.beginEditBlock();
		removal.removeSelectedText();
	}
	if (replacing && !Composition(_owner->textCursor()).isEmpty()) {
		if (base::take(open)) {
			removal.endEditBlock();
		}
		if (alive) {
			auto clear = QInputMethodEvent();
			forward(&clear);
		}
	}
	if (!alive) {
		return true;
	}
	auto insertion = _owner->textCursor();
	if (!removing) {
		insertion.beginEditBlock();
	} else if (!open) {
		insertion.joinPreviousEditBlock();
	}
	insertion.setPosition(insertion.position() + e->replacementStart());
	insertion.setPosition(
		insertion.position() + e->replacementLength(),
		QTextCursor::KeepAnchor);
	if (open
		&& (removal.position() < insertion.selectionStart()
			|| removal.position() > insertion.selectionEnd())) {
		removal.endEditBlock();
		if (!alive) {
			return true;
		}
		insertion.joinPreviousEditBlock();
	}
	insertion.insertText(commit);
	insertion.endEditBlock();
	if (!alive) {
		return true;
	} else if (!e->preeditString().isEmpty()
		|| !attributes.isEmpty()
		|| !Composition(_owner->textCursor()).isEmpty()) {
		auto copy = QInputMethodEvent(e->preeditString(), attributes);
		forward(&copy);
	} else {
		auto cursor = _owner->textCursor();
		cursor.setPosition(cursor.position(), QTextCursor::KeepAnchor);
		// Qt's handler leaves the vertical-movement x at the caret.
		_owner->setTextCursor(cursor);
	}
	return true;
}

} // namespace Ui
