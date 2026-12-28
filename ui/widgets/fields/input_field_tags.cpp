// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/input_field_tags.h"

#include "emoji_suggestions_helper.h"
#include "ui/text/text.h"
#include "ui/widgets/fields/input_field_formats.h"
#include "ui/basic_click_handlers.h"

#include <QtCore/QRegularExpression>

namespace Ui {

using namespace FieldTags;

namespace FieldTags {

[[nodiscard]] bool IsNewline(QChar ch) {
	return (ch == '\r')
		|| (ch == '\n')
		|| (ch == QChar(0xfdd0)) // QTextBeginningOfFrame
		|| (ch == QChar(0xfdd1)) // QTextEndOfFrame
		|| (ch == QChar(QChar::ParagraphSeparator))
		|| (ch == QChar(QChar::LineSeparator));
}

[[nodiscard]] bool IsTagPre(QStringView tag) {
	return tag.startsWith(kTagPre);
}

} // namespace FieldTags

namespace {

[[nodiscard]] bool IsUsernameChar(QChar ch) {
	const auto code = ch.unicode();
	return (code >= 'a' && code <= 'z')
		|| (code >= 'A' && code <= 'Z')
		|| (code >= '0' && code <= '9')
		|| (ch == '_');
}

[[nodiscard]] QStringView TrimmedView(QStringView text) {
	auto from = 0;
	auto till = text.size();
	while (from != till && text[from].isSpace()) {
		++from;
	}
	while (till != from && text[till - 1].isSpace()) {
		--till;
	}
	return text.mid(from, till - from);
}

[[nodiscard]] QString StartingMention(QStringView text) {
	const auto trimmed = TrimmedView(text);
	if (trimmed.size() < 3 || trimmed[0] != '@') {
		return QString();
	}
	auto till = 1;
	while (till != trimmed.size() && IsUsernameChar(trimmed[till])) {
		++till;
	}
	return (till > 1 && till != trimmed.size())
		? trimmed.mid(0, till).toString()
		: QString();
}

} // namespace

namespace FieldTags {

[[nodiscard]] bool HtmlTextMatchesPlainTextStart(
		const QString &htmlText,
		const QString &plainText) {
	const auto htmlMention = StartingMention(QStringView(htmlText));
	return htmlMention.isEmpty()
		|| StartingMention(QStringView(plainText)) == htmlMention;
}

// Drops every formatting tag-part whose occurrences across all tags together
// cover the entire parsed text. Coverage is judged per formatting-part, not
// per individual tag: a part is whole-spanning when the union of the ranges
// of every tag containing it equals [0, text.size()) with no gaps, even when
// inner formatting fragmented that part across several adjacent tags. Such a
// part is removed from the id of every tag that contains it; tags whose id
// becomes empty are erased and the remainder is re-simplified.
void TrimFullCoverageTags(TextWithTags &parsed) {
	const auto full = int(parsed.text.size());
	if (!full || parsed.tags.isEmpty()) {
		return;
	}
	auto parts = std::vector<QString>();
	for (const auto &tag : parsed.tags) {
		for (const auto &part : TextUtilities::SplitTags(tag.id)) {
			auto already = false;
			for (const auto &existing : parts) {
				if (QStringView(existing) == part) {
					already = true;
					break;
				}
			}
			if (!already) {
				parts.push_back(part.toString());
			}
		}
	}
	const auto coversFull = [&](const QString &part) {
		auto spans = std::vector<std::pair<int, int>>();
		for (const auto &tag : parsed.tags) {
			if (TextUtilities::SplitTags(tag.id).contains(QStringView(part))) {
				spans.emplace_back(tag.offset, tag.offset + tag.length);
			}
		}
		if (spans.empty()) {
			return false;
		}
		std::sort(spans.begin(), spans.end());
		if (spans.front().first != 0) {
			return false;
		}
		auto covered = 0;
		for (const auto &[from, till] : spans) {
			if (from > covered) {
				return false;
			}
			covered = std::max(covered, till);
		}
		return (covered >= full);
	};
	auto wholeSpan = std::vector<QString>();
	for (const auto &part : parts) {
		// Quote over whole text was selected, not added by source.
		if ((part == kTagBlockquote) || (part == kTagBlockquoteCollapsed)) {
			continue;
		} else if (coversFull(part)) {
			wholeSpan.push_back(part);
		}
	}
	if (wholeSpan.empty()) {
		return;
	}
	for (auto i = parsed.tags.begin(); i != parsed.tags.end();) {
		auto id = i->id;
		for (const auto &part : wholeSpan) {
			id = TextUtilities::TagWithRemoved(id, part);
		}
		if (id.isEmpty()) {
			i = parsed.tags.erase(i);
		} else {
			i->id = id;
			++i;
		}
	}
	parsed.tags = TextUtilities::SimplifyTags(std::move(parsed.tags));
}

[[nodiscard]] QStringView FindBlockTag(QStringView tag) {
	for (const auto &tag : TextUtilities::SplitTags(tag)) {
		if (IsBlockTag(tag)) {
			return tag;
		}
	}
	return QStringView();
}

[[nodiscard]] bool HasBlockTag(QStringView tag) {
	return !FindBlockTag(tag).isEmpty();
}

} // namespace FieldTags

bool HasSpoilerTag(QStringView tag) {
	return ranges::contains(TextUtilities::SplitTags(tag), kTagSpoiler);
}

namespace FieldTags {

[[nodiscard]] QString WithBlockTagRemoved(QStringView tag) {
	auto list = TextUtilities::SplitTags(tag);
	list.erase(ranges::remove_if(list, IsBlockTag), list.end());
	return list.isEmpty() ? QString() : TextUtilities::JoinTag(list);
}

[[nodiscard]] TextWithTags ShiftLeftBlockTag(TextWithTags text) {
	while (!text.tags.isEmpty() && text.tags.front().length <= 0) {
		text.tags.erase(text.tags.begin());
	}
	if (text.tags.isEmpty()
		|| text.empty()
		|| !IsNewline(text.text.front())) {
		return text;
	}
	auto &tag = text.tags.front();
	if (tag.offset > 0 || !HasBlockTag(tag.id)) {
		return text;
	}
	auto stripped = WithBlockTagRemoved(tag.id);
	if (tag.length == 1) {
		if (stripped.isEmpty()) {
			text.tags.erase(text.tags.begin());
		} else {
			tag.id = stripped;
		}
	} else {
		++tag.offset;
		--tag.length;
		if (!stripped.isEmpty()) {
			text.tags.insert(
				text.tags.begin(),
				TextWithTags::Tag{ 0, 1, stripped });
		}
	}
	return text;
}

[[nodiscard]] TextWithTags ShiftRightBlockTag(TextWithTags text) {
	while (!text.tags.isEmpty() && text.tags.back().length <= 0) {
		text.tags.pop_back();
	}
	if (text.tags.isEmpty()
		|| text.empty()
		|| !IsNewline(text.text.back())) {
		return text;
	}
	auto &tag = text.tags.back();
	if (tag.offset + tag.length < text.text.size() || !HasBlockTag(tag.id)) {
		return text;
	}
	auto stripped = WithBlockTagRemoved(tag.id);
	if (tag.length == 1) {
		if (stripped.isEmpty()) {
			text.tags.pop_back();
		} else {
			tag.id = stripped;
		}
	} else {
		--tag.length;
		if (!stripped.isEmpty()) {
			text.tags.push_back({ int(text.text.size()) - 1, 1, stripped });
		}
	}
	return text;
}

} // namespace FieldTags

bool IsValidMarkdownLink(QStringView link) {
	return (link.indexOf('.') >= 0) || (link.indexOf(':') >= 0);
}

bool IsCustomEmojiLink(QStringView link) {
	return link.startsWith(InputField::kCustomEmojiTagStart);
}

bool IsCustomDateLink(QStringView link) {
	return link.startsWith(InputField::kCustomDateTagStart);
}

namespace FieldTags {

[[nodiscard]] bool IsEditableLinkTag(
		QStringView tag,
		bool instantViewEditorTagsEnabled) {
	return InputField::IsValidMarkdownLink(tag)
		|| InputField::IsCustomDateLink(tag)
		|| (instantViewEditorTagsEnabled
			&& InputField::IsInstantViewAnchorLink(tag));
}

[[nodiscard]] QString TagWithoutInstantViewMath(QStringView tag) {
	return TextUtilities::TagWithRemoved(
		tag.toString(),
		InputField::kTagIvMath);
}

[[nodiscard]] QString TagWithoutOppositeScript(
		const QString &tag,
		const QString &added) {
	if (added == InputField::kTagIvSubscript) {
		return TextUtilities::TagWithRemoved(
			tag,
			InputField::kTagIvSuperscript);
	} else if (added == InputField::kTagIvSuperscript) {
		return TextUtilities::TagWithRemoved(
			tag,
			InputField::kTagIvSubscript);
	}
	return tag;
}

[[nodiscard]] QString TagWithAddedDroppingConflicts(
		const QString &tag,
		const QString &added,
		bool instantViewEditorTagsEnabled) {
	if (instantViewEditorTagsEnabled
		&& added == InputField::kTagIvMath) {
		return InputField::kTagIvMath;
	}
	const auto base = (instantViewEditorTagsEnabled
			&& added != InputField::kTagIvMath)
		? TagWithoutOppositeScript(TagWithoutInstantViewMath(tag), added)
		: tag;
	return TextUtilities::TagWithAdded(base, added);
}

[[nodiscard]] QString CheckFullTextTag(
		const TextWithTags &textWithTags,
		const QString &tag,
		bool instantViewEditorTagsEnabled = false) {
	auto resultLink = QString();
	const auto checkingLink = (tag == kTagCheckLinkMeta);
	const auto &text = textWithTags.text;
	auto from = 0;
	auto till = int(text.size());
	const auto adjust = [&] {
		for (; from != till; ++from) {
			if (!IsNewline(text[from]) && !Text::IsSpace(text[from])) {
				break;
			}
		}
	};
	for (const auto &existing : textWithTags.tags) {
		adjust();
		if (existing.offset > from) {
			return QString();
		}
		auto found = false;
		for (const auto &single : TextUtilities::SplitTags(existing.id)) {
			if (checkingLink
				&& IsEditableLinkTag(single, instantViewEditorTagsEnabled)) {
				if (resultLink.isEmpty()) {
					resultLink = single.toString();
					found = true;
					break;
				} else if (QStringView(resultLink) == single) {
					found = true;
					break;
				}
				return QString();
			} else if (!checkingLink) {
				const auto matches = [&] {
					if (tag == kTagPre) {
						return IsTagPre(single);
					}
					const auto normalized = IsTagPre(single)
						? QStringView(kTagCode)
						: single;
					return QStringView(tag) == normalized;
				}();
				if (matches) {
					found = true;
					break;
				}
			}
		}
		if (!found) {
			return QString();
		}
		from = std::clamp(existing.offset + existing.length, from, till);
	}
	while (till != from) {
		if (!IsNewline(text[till - 1]) && !Text::IsSpace(text[till - 1])) {
			break;
		}
		--till;
	}
	return (from < till) ? QString() : checkingLink ? resultLink : tag;
}

[[nodiscard]] bool HasFullTextTag(
		const TextWithTags &textWithTags,
		const QString &tag) {
	return !CheckFullTextTag(textWithTags, tag).isEmpty();
}

[[nodiscard]] QString ReadPreLanguageName(
		const QString &text,
		int preStart,
		int preLength) {
	auto view = QStringView(text).mid(preStart, preLength);
	static const auto expression = QRegularExpression(
		"^([a-zA-Z0-9\\+\\-]+)[\\r\\n]");
	const auto m = expression.match(view);
	return m.hasMatch() ? m.captured(1).toLower() : QString();
}

[[nodiscard]] QString TagWithoutCustomEmoji(QStringView tag) {
	auto tags = TextUtilities::SplitTags(tag);
	for (auto i = tags.begin(); i != tags.end();) {
		if (IsCustomEmojiLink(*i)) {
			i = tags.erase(i);
		} else {
			++i;
		}
	}
	return TextUtilities::JoinTag(tags);
}

[[nodiscard]] TextWithTags PrepareForInsert(TextWithTags data) {
	auto &text = data.text;
	auto length = int(data.text.size());
	const auto newline = [&](int position) {
		return IsNewline(text.at(position));
	};
	const auto force = [&](int position, QChar ch) {
		if (text.at(position) != ch) {
			// Don't detach unnecessary.
			text[position] = ch;
		}
	};
	for (auto i = 0, length = int(data.text.size()); i != length; ++i) {
		if (newline(i)) {
			force(i, kSoftLine);
		}
	}
	for (auto i = data.tags.begin(); i != data.tags.end();) {
		auto &tagStart = *i;
		const auto &id = tagStart.id;
		auto from = std::min(tagStart.offset, length);
		auto till = std::min(tagStart.offset + tagStart.length, length);
		if (from >= till) {
			i = data.tags.erase(i);
			continue;
		}
		const auto block = FindBlockTag(id);
		if (block.isEmpty()) {
			++i;
			continue;
		}
		auto j = i + 1;
		for (; j != data.tags.end(); ++j) {
			auto &next = *j;
			if (next.offset > till || FindBlockTag(next.id) != block) {
				break;
			}
			till = std::min(next.offset + next.length, length);
		}
		auto &tagEnd = *(j - 1);

		if (from > 0 && newline(from - 1)) {
			force(from - 1, kHardLine);
		} else if (newline(from)) {
			force(from, kHardLine);
			++from;
			++tagStart.offset;
		} else if (from > 0) {
			data.text.insert(from, kHardLine);
			++length;

			for (auto &tag : data.tags) {
				if (tag.offset >= from) {
					++tag.offset;
				} else if (tag.offset + tag.length > from) {
					++tag.length;
				}
			}
			++from;
			++till;
		}
		if (till < length && newline(till)) {
			force(till, kHardLine);
		} else if (newline(till - 1)) {
			force(till - 1, kHardLine);
			--till;
			--tagEnd.length;
		} else if (till < length) {
			data.text.insert(till, kHardLine);
			++length;

			for (auto &tag : data.tags) {
				if (tag.offset >= till) {
					++tag.offset;
				} else if (tag.offset + tag.length > till) {
					++tag.length;
				}
			}
		}
		i = j;
	}
	return data;
}

TextWithTags ApplyMarkdownTags(
		const TextWithTags &original,
		const std::vector<InputField::MarkdownTag> &markdownTags) {
	const auto &originalText = original.text;
	const auto &originalTags = original.tags;

	// Ignore tags that partially intersect some http-links.
	// This will allow sending http://test.com/__test__/test correctly.
	const auto links = TextUtilities::ParseEntities(
		originalText,
		0).entities;

	auto result = TextWithTags();
	result.text.reserve(originalText.size());
	result.tags.reserve(originalTags.size() + markdownTags.size());
	auto removed = 0;
	auto originalTag = originalTags.begin();
	const auto originalTagsEnd = originalTags.end();
	const auto addOriginalTagsUpTill = [&](int offset) {
		while (originalTag != originalTagsEnd
			&& originalTag->offset + originalTag->length <= offset) {
			result.tags.push_back(*originalTag++);
			result.tags.back().offset -= removed;
		}
	};
	auto from = 0;
	const auto addOriginalTextUpTill = [&](int offset) {
		if (offset > from) {
			result.text.append(base::StringViewMid(originalText, from, offset - from));
		}
	};
	auto link = links.begin();
	const auto linksEnd = links.end();
	for (const auto &tag : markdownTags) {
		const auto tagLength = int(tag.tag.size());
		if (!tag.closed || tag.adjustedStart < from) {
			continue;
		}
		auto entityLength = tag.adjustedLength - 2 * tagLength;
		if (entityLength <= 0) {
			continue;
		}
		addOriginalTagsUpTill(tag.adjustedStart);
		const auto tagAdjustedEnd = tag.adjustedStart + tag.adjustedLength;
		if (originalTag != originalTagsEnd
			&& originalTag->offset < tagAdjustedEnd) {
			continue;
		}
		while (link != linksEnd
			&& link->offset() + link->length() <= tag.adjustedStart) {
			++link;
		}
		if (link != linksEnd
			&& link->offset() < tagAdjustedEnd
			&& (link->offset() + link->length() > tagAdjustedEnd
				|| link->offset() < tag.adjustedStart)) {
			continue;
		}
		addOriginalTextUpTill(tag.adjustedStart);

		auto tagId = tag.tag;
		auto entityStart = tag.adjustedStart + tagLength;
		if (tagId == kTagPre) {
			// Remove redundant newlines for pre.
			// If ``` is on a separate line add only one newline.
			const auto languageName = ReadPreLanguageName(
				originalText,
				entityStart,
				entityLength);
			if (!languageName.isEmpty()) {
				// ```language-name{\n}code
				entityStart += languageName.size() + 1;
				entityLength -= languageName.size() + 1;
				tagId += languageName;
			} else if (IsNewline(originalText[entityStart])
				&& (result.text.isEmpty()
					|| IsNewline(result.text[result.text.size() - 1]))) {
				++entityStart;
				--entityLength;
			}
			const auto entityEnd = entityStart + entityLength;
			if (IsNewline(originalText[entityEnd - 1])
				&& (originalText.size() <= entityEnd + tagLength
					|| IsNewline(originalText[entityEnd + tagLength]))) {
				--entityLength;
			}
		}

		if (entityLength > 0) {
			// Add tag text and entity.
			result.tags.push_back(TextWithTags::Tag{
				int(result.text.size()),
				entityLength,
				tagId });
			result.text.append(base::StringViewMid(
				originalText,
				entityStart,
				entityLength));
		}

		from = tag.adjustedStart + tag.adjustedLength;
		removed += (tag.adjustedLength - entityLength);
	}
	addOriginalTagsUpTill(originalText.size());
	addOriginalTextUpTill(originalText.size());
	return result;
}

} // namespace FieldTags

} // namespace Ui
