// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/input_field.h"

#include "ui/widgets/fields/field_document.h"

#include <QtWidgets/QTextEdit>

namespace Ui {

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
