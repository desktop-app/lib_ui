// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/input_field.h"

#include "ui/widgets/fields/field_document.h"

#include <QtCore/QMimeData>
#include <QtGui/QTextBlock>
#include <QtGui/QTextLayout>
#include <QtWidgets/QTextEdit>

namespace Ui {
namespace {

[[nodiscard]] QString Composition(not_null<QTextEdit*> edit) {
	return edit->textCursor().block().layout()->preeditAreaText();
}

[[nodiscard]] QMimeData *Payload(not_null<QInputMethodEvent*> e) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
	for (const auto &attribute : e->attributes()) {
		if (attribute.type == QInputMethodEvent::MimeData) {
			return attribute.value.value<QMimeData*>();
		}
	}
#endif // Qt >= 6.10
	return nullptr;
}

[[nodiscard]] QList<QInputMethodEvent::Attribute> WithoutMimeData(
		QList<QInputMethodEvent::Attribute> attributes) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
	attributes.removeIf([](const QInputMethodEvent::Attribute &attribute) {
		return (attribute.type == QInputMethodEvent::MimeData);
	});
#endif // Qt >= 6.10
	return attributes;
}

} // namespace

bool InputField::InputMethodCommit::Paste(
		not_null<InputField*> field,
		not_null<QInputMethodEvent*> e) {
	const auto payload = Payload(e);
	const auto edit = field->rawTextEdit();
	if (!payload
		|| edit->textCursor().isNull()
		|| !(edit->textInteractionFlags() & Qt::TextEditable)
		|| (e->commitString().isEmpty() && !e->replacementLength())) {
		return false;
	}
	const auto alive = QPointer<QTextEdit>(edit.get());
	const auto attributes = WithoutMimeData(e->attributes());
	if (!field->canInsertFromMimeDataInner(payload)) {
		if (alive) {
			auto plain = QInputMethodEvent(e->preeditString(), attributes);
			plain.setCommitString(
				e->commitString(),
				e->replacementStart(),
				e->replacementLength());
			field->inputMethodEventInner(&plain);
		}
		return true;
	} else if (!alive) {
		return true;
	}
	field->insertFromMimeDataInner(payload);
	if (alive
		&& (!e->preeditString().isEmpty()
			|| !attributes.isEmpty()
			|| !Composition(edit).isEmpty())) {
		auto rest = QInputMethodEvent(e->preeditString(), attributes);
		field->inputMethodEventInner(&rest);
	}
	return true;
}

bool InputField::InputMethodCommit::Finish(
		const base::weak_qptr<InputField> &field) {
	if (!field) {
		return false;
	}
	if (field->_rules->inputMethodFinished()) {
		const auto edit = field->rawTextEdit();
		const auto size = edit->size();
		field->_rules->handleContentsChanged();
		if (field && edit->size() != size) {
			// Qt has scrolled to the caret and kept its x in the old size.
			auto cursor = edit->textCursor();
			cursor.setVerticalMovementX(-1);
			edit->setTextCursor(cursor);
		}
	}
	return bool(field);
}

} // namespace Ui
