// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/input_field_formats.h"

#include "ui/widgets/fields/input_field_tags.h"

namespace Ui {

using namespace FieldTags;

namespace {

// We need unique tags otherwise same custom emoji would join in a single
// QTextCharFormat with the same properties, including kCustomEmojiText.
auto GlobalCustomEmojiCounter = 0;

} // namespace

QString MakeUniqueCustomEmojiLink(QStringView link) {
	if (!IsCustomEmojiLink(link)) {
		return link.toString();
	}
	const auto index = link.indexOf('?');
	const auto data = (index < 0)
		? link
		: base::StringViewMid(link, 0, index);
	return data.toString()
		+ u"?"_q
		+ QString::number(++GlobalCustomEmojiCounter);
}

uint64 CustomEmojiIdFromLink(QStringView link) {
	return InputField::CustomEmojiEntityData(link).toULongLong();
}

void ApplyTagFormat(QTextCharFormat &to, const QTextCharFormat &from) {
	if (from.hasProperty(kTagProperty)) {
		to.setProperty(
			kTagProperty,
			TagWithoutCustomEmoji(from.property(kTagProperty).toString()));
	}
	to.setProperty(kReplaceTagId, from.property(kReplaceTagId));
	to.setFont(from.font());
	to.setVerticalAlignment(from.verticalAlignment());
	if (from.hasProperty(QTextFormat::ForegroundBrush)) {
		to.setForeground(from.brushProperty(QTextFormat::ForegroundBrush));
	}
	if (from.hasProperty(QTextFormat::BackgroundBrush)) {
		to.setBackground(from.brushProperty(QTextFormat::BackgroundBrush));
	}
}

QString FullTag(
		const QTextCharFormat &ch,
		const QTextBlockFormat &block) {
	auto simple = WithBlockTagRemoved(ch.property(kTagProperty).toString());
	auto quote = block.property(kQuoteFormatId).toString();
	return quote.isEmpty()
		? simple
		: simple.isEmpty()
		? quote
		: TextUtilities::TagWithAdded(simple, quote);
}

QTextCharFormat PrepareCollapsedQuoteFormat(int quoteId) {
	auto result = QTextCharFormat();
	result.setObjectType(kCollapsedQuoteFormat);
	result.setProperty(kTagProperty, kTagBlockquoteCollapsed);
	result.setProperty(kQuoteId, quoteId);
	result.setVerticalAlignment(QTextCharFormat::AlignNormal);
	return result;
}

void InsertEmojiFormat(QTextCursor cursor, QTextCharFormat format) {
	ApplyTagFormat(format, cursor.charFormat());
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	cursor.insertText(kObjectReplacement, format);
}

void InsertCustomEmojiFormat(
		QTextCursor cursor,
		const QString &text,
		const QString &link,
		const QTextCharFormat &look) {
	const auto unique = MakeUniqueCustomEmojiLink(link);
	auto format = QTextCharFormat();
	format.setObjectType(kCustomEmojiFormat);
	format.setProperty(kCustomEmojiText, text);
	format.setProperty(kCustomEmojiLink, unique);
	format.setProperty(kCustomEmojiId, CustomEmojiIdFromLink(link));
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	format.merge(look);
	ApplyTagFormat(format, cursor.charFormat());
	format.setVerticalAlignment(QTextCharFormat::AlignTop);
	format.setProperty(kTagProperty, TagWithAddedDroppingConflicts(
		format.property(kTagProperty).toString(),
		unique,
		true));
	cursor.insertText(kObjectReplacement, format);
}

} // namespace Ui
