// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/widgets/fields/input_field.h"

// Rules about the tags of a text, for each field with formatting. None of
// them knows a widget, a style or a document.
namespace Ui::FieldTags {

[[nodiscard]] bool IsNewline(QChar ch);
[[nodiscard]] bool IsTagPre(QStringView tag);
[[nodiscard]] bool HtmlTextMatchesPlainTextStart(
	const QString &htmlText,
	const QString &plainText);
void TrimFullCoverageTags(TextWithTags &parsed);
[[nodiscard]] QStringView FindBlockTag(QStringView tag);
[[nodiscard]] bool HasBlockTag(QStringView tag);
[[nodiscard]] QString WithBlockTagRemoved(QStringView tag);
[[nodiscard]] TextWithTags ShiftLeftBlockTag(TextWithTags text);
[[nodiscard]] TextWithTags ShiftRightBlockTag(TextWithTags text);
[[nodiscard]] bool IsEditableLinkTag(
	QStringView tag,
	bool instantViewEditorTagsEnabled);
[[nodiscard]] QString TagWithoutInstantViewMath(QStringView tag);
[[nodiscard]] QString TagWithoutOppositeScript(
	const QString &tag,
	const QString &added);
[[nodiscard]] QString TagWithAddedDroppingConflicts(
	const QString &tag,
	const QString &added,
	bool instantViewEditorTagsEnabled);
[[nodiscard]] QString CheckFullTextTag(
	const TextWithTags &textWithTags,
	const QString &tag,
	bool instantViewEditorTagsEnabled);
[[nodiscard]] bool HasFullTextTag(
	const TextWithTags &textWithTags,
	const QString &tag);
[[nodiscard]] QString ReadPreLanguageName(
	const QString &text,
	int preStart,
	int preLength);
[[nodiscard]] QString TagWithoutCustomEmoji(QStringView tag);
[[nodiscard]] TextWithTags PrepareForInsert(TextWithTags data);

// A part of a text with the same format, each emoji being one symbol in it.
struct MarkdownPiece {
	QString text;
	int adjustedLength = 0;
	QString tag;
};
[[nodiscard]] std::vector<InputField::MarkdownTag> FindMarkdownTags(
	const std::vector<MarkdownPiece> &pieces);
[[nodiscard]] TextWithTags ApplyMarkdownTags(
	const TextWithTags &original,
	const std::vector<InputField::MarkdownTag> &markdownTags);

} // namespace Ui::FieldTags
