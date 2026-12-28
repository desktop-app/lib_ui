// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/field_document.h"

#include "ui/widgets/fields/input_field_formats.h"

#include <QtGui/QTextBlock>
#include <QtGui/QTextDocument>

namespace Ui {
namespace {

[[nodiscard]] bool CrossesBlockEdge(
		not_null<QTextDocument*> document,
		InputFieldTextRange range,
		QStringView tag) {
	if (IsBlockTag(tag) || TextUtilities::IsSeparateTag(tag)) {
		return false;
	}
	const auto first = document->findBlock(range.from);
	const auto last = document->findBlock(range.till);
	if (first == last) {
		return false;
	}
	for (auto block = first; block.isValid(); block = block.next()) {
		if (HasBlockTag(block)) {
			return true;
		} else if (block == last) {
			break;
		}
	}
	return false;
}

} // namespace

bool FieldDocument::formatAcrossBlocks(
		TextRange range,
		const TextWithTags &textWithTags,
		const QString &tag) {
	if (!CrossesBlockEdge(_document, range, tag)) {
		return false;
	}
	finishMarkdownTagChange(range, textWithTags, true);
	return true;
}

void FieldDocument::resetFormatAcrossBlocks(
		QTextCursor &cursor,
		TextRange range,
		const QTextCharFormat &clean) {
	for (auto block = _document->findBlock(range.till)
		; block.isValid()
		; block = block.previous()) {
		const auto position = block.position();
		const auto from = std::max(range.from, position);
		const auto till = std::min(
			range.till,
			position + block.length() - 1);
		const auto text = block.text();
		const auto slice = QStringView(text).mid(
			from - position,
			till - from);
		if (slice.contains(QChar(QChar::ObjectReplacementCharacter))) {
			auto expanded = getTextWithTagsPart(from, till).text;
			expanded.replace('\n', QChar::LineSeparator);
			cursor.setPosition(from);
			cursor.setPosition(till, QTextCursor::KeepAnchor);
			cursor.insertText(expanded, clean);
		}
		if (position <= range.from) {
			break;
		}
	}
	cursor.setPosition(range.from);
	cursor.setPosition(
		range.from + _realCharsAdded,
		QTextCursor::KeepAnchor);
	cursor.setCharFormat(clean);
	cursor.clearSelection();
}

std::optional<TextWithTags> FieldDocument::linkLabelAcrossBlocks(
		TextRange range,
		const QString &link,
		const TextWithTags &label) {
	if (!CrossesBlockEdge(_document, range, link)) {
		return std::nullopt;
	}
	auto result = getTextWithTagsPart(range.from, range.till);
	if (result.text == label.text) {
		result.tags = label.tags;
	} else if (QString(result.text).replace('\n', ' ') != label.text) {
		return std::nullopt;
	}
	return result;
}

} // namespace Ui
