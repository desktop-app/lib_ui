// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/widgets/fields/input_field.h"

namespace Ui {

class FieldDocumentOwner;

inline constexpr auto kInstantReplaceRandomId = QTextFormat::UserProperty;
inline constexpr auto kInstantReplaceWhatId = QTextFormat::UserProperty + 1;
inline constexpr auto kInstantReplaceWithId = QTextFormat::UserProperty + 2;
inline constexpr auto kReplaceTagId = QTextFormat::UserProperty + 3;
inline constexpr auto kTagProperty = QTextFormat::UserProperty + 4;
inline constexpr auto kCustomEmojiText = QTextFormat::UserProperty + 5;
inline constexpr auto kCustomEmojiLink = QTextFormat::UserProperty + 6;
inline constexpr auto kCustomEmojiId = QTextFormat::UserProperty + 7;
inline constexpr auto kQuoteFormatId = QTextFormat::UserProperty + 8;
inline constexpr auto kQuoteId = QTextFormat::UserProperty + 9;
inline constexpr auto kPreLanguage = QTextFormat::UserProperty + 10;
inline constexpr auto kMisspelledProperty = QTextFormat::UserProperty + 11;
inline constexpr auto kCollapsedQuoteFormat = QTextFormat::UserObject + 1;
inline constexpr auto kCustomEmojiFormat = QTextFormat::UserObject + 2;

inline constexpr auto kObjectReplacementCh =
	QChar(QChar::ObjectReplacementCharacter);
const auto kObjectReplacement = QString::fromRawData(
	&kObjectReplacementCh,
	1);
inline const auto &kTagBold = InputField::kTagBold;
inline const auto &kTagItalic = InputField::kTagItalic;
inline const auto &kTagUnderline = InputField::kTagUnderline;
inline const auto &kTagStrikeOut = InputField::kTagStrikeOut;
inline const auto &kTagCode = InputField::kTagCode;
inline const auto &kTagPre = InputField::kTagPre;
inline const auto &kTagBlockquote = InputField::kTagBlockquote;
inline const auto &kTagBlockquoteCollapsed = InputField::kTagBlockquoteCollapsed;
inline const auto &kTagSpoiler = InputField::kTagSpoiler;
const auto kTagCheckLinkMeta = u"^:/:/:^"_q;
const auto kSoftLine = QChar::LineSeparator;
const auto kHardLine = QChar::ParagraphSeparator;

class TagAccumulator {
public:
	explicit TagAccumulator(TextWithTags::Tags &tags) : _tags(tags) {
	}

	[[nodiscard]] bool changed() const {
		return _changed;
	}
	[[nodiscard]] QString currentTag() const {
		return _currentTagId;
	}

	void feed(const QString &randomTagId, int currentPosition) {
		if (randomTagId == _currentTagId) {
			return;
		}

		if (!_currentTagId.isEmpty()) {
			const auto tag = TextWithTags::Tag{
				_currentStart,
				currentPosition - _currentStart,
				_currentTagId
			};
			if (tag.length > 0) {
				if (_currentTag >= _tags.size()) {
					_changed = true;
					_tags.push_back(tag);
				} else if (_tags[_currentTag] != tag) {
					_changed = true;
					_tags[_currentTag] = tag;
				}
				++_currentTag;
			}
		}
		_currentTagId = randomTagId;
		_currentStart = currentPosition;
	}

	void finish() {
		if (_currentTag < _tags.size()) {
			_tags.resize(_currentTag);
			_changed = true;
		}
	}

private:
	TextWithTags::Tags &_tags;
	bool _changed = false;

	int _currentTag = 0;
	int _currentStart = 0;
	QString _currentTagId;

};

[[nodiscard]] QString FullTag(
	const QTextCharFormat &ch,
	const QTextBlockFormat &block);
[[nodiscard]] QString MakeUniqueCustomEmojiLink(QStringView link);
[[nodiscard]] uint64 CustomEmojiIdFromLink(QStringView link);
[[nodiscard]] QTextCharFormat PrepareCollapsedQuoteFormat(int quoteId);
void ApplyTagFormat(QTextCharFormat &to, const QTextCharFormat &from);
void InsertEmojiFormat(QTextCursor cursor, QTextCharFormat format);
void InsertCustomEmojiFormat(
	QTextCursor cursor,
	const QString &text,
	const QString &link,
	const QTextCharFormat &look);
void RemoveDocumentTags(
	not_null<FieldDocumentOwner*> owner,
	not_null<QTextDocument*> document,
	int from,
	int end);

[[nodiscard]] bool HasSpoilerTag(QStringView tag);
[[nodiscard]] bool IsValidMarkdownLink(QStringView link);
[[nodiscard]] bool IsCustomEmojiLink(QStringView link);
[[nodiscard]] bool IsCustomDateLink(QStringView link);

} // namespace Ui
