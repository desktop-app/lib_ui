// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "ui/widgets/fields/markdown_blockquotes.h"

#include "ui/widgets/fields/input_field.h"

#include <range/v3/algorithm/contains.hpp>

#include <array>

namespace Ui {
namespace {

struct Line {
	int from = 0;
	int till = 0;
	bool escaped = false;
};

[[nodiscard]] bool AllowsPrefix(
		Line line,
		bool continued,
		TextWithTags::Tags::const_iterator tag,
		TextWithTags::Tags::const_iterator end) {
	static const auto styles = std::array<QStringView, 5>{
		InputField::kTagBold,
		InputField::kTagItalic,
		InputField::kTagUnderline,
		InputField::kTagStrikeOut,
		InputField::kTagSpoiler,
	};
	const auto content = std::min(
		line.till,
		line.from + (line.escaped ? 3 : 2));
	for (; tag != end && tag->offset < line.till; ++tag) {
		const auto covers = (tag->offset < content);
		if (covers
			&& (!continued
				|| tag->offset >= line.from
				|| tag->offset + tag->length <= content)) {
			return false;
		}
		for (const auto part : TextUtilities::SplitTags(tag->id)) {
			if (IsBlockTag(part)
				|| (covers && !ranges::contains(styles, part))) {
				return false;
			}
		}
	}
	return true;
}

[[nodiscard]] std::vector<Line> CollectLines(const TextWithTags &text) {
	auto result = std::vector<Line>();
	auto confirmed = size_t(0);
	auto tag = text.tags.cbegin();
	const auto end = text.tags.cend();
	const auto view = QStringView(text.text);
	for (auto from = 0; from < view.size();) {
		const auto newline = int(view.indexOf(u'\n', from));
		const auto till = (newline < 0) ? int(view.size()) : newline;
		const auto line = view.mid(from, till - from);
		const auto escaped = line.startsWith(u"\\> ");
		const auto item = Line{ from, till, escaped };
		from = till + 1;
		if (!escaped && line != u">" && !line.startsWith(u"> ")) {
			continue;
		}
		const auto continued = !escaped
			&& !result.empty()
			&& !result.back().escaped
			&& (result.back().till + 1 == item.from);
		if (!continued) {
			result.resize(confirmed);
		}
		while (tag != end && tag->offset + tag->length <= item.from) {
			++tag;
		}
		if (!AllowsPrefix(item, continued, tag, end)) {
			continue;
		}
		const auto blank = !escaped && line.mid(1).trimmed().isEmpty();
		if (!blank || continued) {
			result.push_back(item);
			if (!blank) {
				confirmed = result.size();
			}
		}
	}
	result.resize(confirmed);
	return result;
}

void AppendTag(TextWithTags::Tags &tags, int from, int length, QString id) {
	if (!tags.empty()
		&& tags.back().offset + tags.back().length == from
		&& tags.back().id == id) {
		tags.back().length += length;
	} else {
		tags.push_back({ from, length, std::move(id) });
	}
}

[[nodiscard]] bool HasQuotePrefix(QStringView text) {
	for (auto i = text.indexOf(u'>')
		; i >= 0 && i + 1 < text.size()
		; i = text.indexOf(u'>', i + 1)) {
		const auto from = (i && text[i - 1] == u'\\') ? i - 1 : i;
		if (text[i + 1] == u' ' && (!from || text[from - 1] == u'\n')) {
			return true;
		}
	}
	return false;
}

}

TextWithTags ApplyMarkdownBlockquotes(
		TextWithTags text,
		QStringView originalText) {
	if (HasQuotePrefix(originalText)) {
		return text;
	}
	const auto lines = CollectLines(text);
	if (lines.empty()) {
		return text;
	}

	auto result = TextWithTags();
	result.text.reserve(text.text.size());
	result.tags.reserve(text.tags.size() + lines.size());
	auto tag = text.tags.cbegin();
	const auto end = text.tags.cend();
	const auto append = [&](int from, int till, bool quote) {
		const auto shift = from - int(result.text.size());
		result.text.append(QStringView(text.text).mid(from, till - from));
		while (from < till) {
			while (tag != end && tag->offset + tag->length <= from) {
				++tag;
			}
			auto next = till;
			auto id = QString();
			if (tag != end && tag->offset <= from) {
				next = std::min(till, tag->offset + tag->length);
				id = tag->id;
			} else if (tag != end) {
				next = std::min(till, tag->offset);
			}
			if (quote) {
				id = TextUtilities::TagWithAdded(
					id,
					InputField::kTagBlockquote);
			}
			if (!id.isEmpty()) {
				AppendTag(
					result.tags,
					from - shift,
					next - from,
					std::move(id));
			}
			from = next;
		}
	};
	auto copied = 0;
	auto quoted = false;
	for (const auto &line : lines) {
		const auto join = quoted
			&& !line.escaped
			&& (copied + 1 == line.from);
		append(copied, line.from, join);
		quoted = !line.escaped;
		const auto skip = quoted ? std::min(2, line.till - line.from) : 1;
		append(line.from + skip, line.till, quoted);
		copied = line.till;
	}
	append(copied, int(text.text.size()), false);
	return result;
}

}
