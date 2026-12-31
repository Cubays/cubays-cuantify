#include "presets.h"
#include "popup_layout.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace cuantify::fx {

namespace {

constexpr std::string_view kChainPrefix   = "cuantify-chain:1";
constexpr std::string_view kSlotPrefix    = "cuantify-slot:1";
constexpr std::string_view kStepsPrefix   = "cuantify-steps:1";
constexpr std::string_view kPresetsPrefix = "cuantify-presets:1";
constexpr int32_t          kPageSize      = 16;

std::string escapeField(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        switch (ch) {
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case ';':  out += "\\;"; break;
        case '=':  out += "\\="; break;
        case '|':  out += "\\|"; break;
        default:   out.push_back(ch); break;
        }
    }
    return out;
}

bool unescapeField(std::string_view s, std::string& out)
{
    out.clear();
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out.push_back(s[i]);
            continue;
        }
        if (i + 1 >= s.size()) return false;
        const char next = s[++i];
        switch (next) {
        case '\\': out.push_back('\\'); break;
        case 'n':  out.push_back('\n'); break;
        case 'r':  out.push_back('\r'); break;
        case ';':  out.push_back(';'); break;
        case '=':  out.push_back('='); break;
        case '|':  out.push_back('|'); break;
        default:   return false;
        }
    }
    return true;
}

std::vector<std::string_view> splitUnescaped(std::string_view s, char delim)
{
    std::vector<std::string_view> parts;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            continue;
        }
        if (s[i] == delim) {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(s.substr(start));
    return parts;
}

size_t findUnescaped(std::string_view s, char ch)
{
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            continue;
        }
        if (s[i] == ch) return i;
    }
    return std::string_view::npos;
}

std::vector<std::string_view> splitLines(std::string_view text)
{
    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

std::string_view trimAscii(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

bool parseIntRange(std::string_view s, int32_t low, int32_t high, int32_t& out)
{
    if (s.empty()) return false;
    int32_t v = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size() || v < low || v > high) return false;
    out = v;
    return true;
}

void appendFeelLine(std::string& out, const Feel& feel)
{
    out += "feel";
    for (size_t i = 0; i < 3; ++i) {
        const double v = validValue(kFeel[i], i == 0 ? feel.timing : i == 1 ? feel.length : feel.velocity);
        out += '|';
        out += kFeel[i].id;
        out += '=';
        out += stored(kFeel[i], v);
    }
    out += '\n';
}

bool parseFeelLine(std::string_view line, Feel& feel)
{
    const auto parts = splitUnescaped(line, '|');
    if (parts.empty() || parts[0] != "feel") return false;
    Feel parsed;
    for (size_t i = 1; i < parts.size(); ++i) {
        const size_t eq = findUnescaped(parts[i], '=');
        if (eq == std::string_view::npos) return false;
        const std::string_view k = parts[i].substr(0, eq);
        const std::string_view v = parts[i].substr(eq + 1);
        for (size_t fi = 0; fi < 3; ++fi) {
            if (k == kFeel[fi].id) {
                double val = 0.0;
                if (readStored(kFeel[fi], v, val)) parsed.at(fi) = val;
            }
        }
    }
    feel = parsed;
    return true;
}

void appendSlotLine(std::string& out, const SlotState& slot)
{
    const Effect* e = findEffect(slot.effectId);
    if (!e) return;
    out += "slot|id=";
    out += escapeField(e->id);
    out += slot.bypassed ? "|bp=1" : "|bp=0";
    out += slot.collapsed ? "|cl=1" : "|cl=0";
    out += "|v=";
    for (size_t i = 0; i < e->controls.size(); ++i) {
        if (i > 0) out += ';';
        const double raw = i < slot.values.size() ? slot.values[i] : e->controls[i].initial;
        out += escapeField(e->controls[i].id);
        out += '=';
        out += escapeField(stored(e->controls[i], raw));
    }
    if (usesSequence(e->id)) {
        out += "|seq=";
        out += slot.sequence.text();
    }
    if (usesEnvelope(e->id)) {
        out += "|env=";
        out += slot.envelope.text();
    }
    out += '\n';
}

enum class SlotParse { Ok, UnknownEffect, Invalid };

SlotParse parseSlotLine(std::string_view line, SlotState& out)
{
    const auto parts = splitUnescaped(line, '|');
    if (parts.empty() || parts[0] != "slot") return SlotParse::Invalid;

    bool hasId = false;
    std::string id;
    bool bypassed = false;
    bool collapsed = false;
    std::string_view valuesPart;
    bool hasSeq = false;
    std::string_view seqPart;
    bool hasEnv = false;
    std::string_view envPart;

    for (size_t i = 1; i < parts.size(); ++i) {
        const size_t eq = findUnescaped(parts[i], '=');
        if (eq == std::string_view::npos) return SlotParse::Invalid;
        const std::string_view k = parts[i].substr(0, eq);
        const std::string_view v = parts[i].substr(eq + 1);
        if (k == "id") {
            if (!unescapeField(v, id) || id.empty()) return SlotParse::Invalid;
            hasId = true;
        } else if (k == "bp") {
            if (v != "0" && v != "1") return SlotParse::Invalid;
            bypassed = (v == "1");
        } else if (k == "cl") {
            if (v != "0" && v != "1") return SlotParse::Invalid;
            collapsed = (v == "1");
        } else if (k == "v") {
            valuesPart = v;
        } else if (k == "seq") {
            hasSeq = true;
            seqPart = v;
        } else if (k == "env") {
            hasEnv = true;
            envPart = v;
        }
    }

    if (!hasId) return SlotParse::Invalid;
    const Effect* e = findEffect(id);
    if (!e) return SlotParse::UnknownEffect;

    SlotState slot = makeSlotState(e->id);
    slot.bypassed = bypassed;
    slot.collapsed = collapsed;

    if (!valuesPart.empty()) {
        for (std::string_view pair : splitUnescaped(valuesPart, ';')) {
            if (pair.empty()) continue;
            const size_t eq = findUnescaped(pair, '=');
            if (eq == std::string_view::npos) continue;
            std::string ck, cv;
            if (!unescapeField(pair.substr(0, eq), ck) || !unescapeField(pair.substr(eq + 1), cv)) continue;
            for (size_t ci = 0; ci < e->controls.size(); ++ci) {
                if (ck == e->controls[ci].id) {
                    double val = 0.0;
                    if (readStored(e->controls[ci], cv, val)) slot.values[ci] = val;
                    break;
                }
            }
        }
    }

    if (usesSequence(e->id)) {
        if (hasSeq) {
            Sequence seq;
            if (!seq.read(seqPart)) return SlotParse::Invalid;
            slot.sequence = seq;
        } else if (e->id == std::string_view("chop")) {
            slot.sequence = Sequence::make(false, slot.values[0]);
        } else {
            slot.sequence = Sequence::make(true, 0.0);
        }
    }
    if (usesEnvelope(e->id) && hasEnv) {
        Envelope env;
        if (!env.read(envPart)) return SlotParse::Invalid;
        slot.envelope = env;
    }

    out = std::move(slot);
    return SlotParse::Ok;
}

void appendChainBody(std::string& out, const ChainState& state)
{
    appendFeelLine(out, state.feel);
    size_t count = 0;
    for (const SlotState& slot : state.slots) {
        if (count >= kMaxChainSlots) break;
        if (!findEffect(slot.effectId)) continue;
        appendSlotLine(out, slot);
        ++count;
    }
}

} // namespace

std::string serializeChain(const ChainState& state)
{
    std::string out(kChainPrefix);
    out += '\n';
    out += "name=";
    out += escapeField(state.presetName);
    out += '\n';
    appendChainBody(out, state);
    return out;
}

bool parseChain(std::string_view text, ChainState& out)
{
    const auto lines = splitLines(text);
    if (lines.empty() || lines[0] != kChainPrefix) return false;

    ChainState parsed;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string_view line = lines[i];
        if (line.empty()) continue;
        if (line.starts_with("name=")) {
            if (!unescapeField(line.substr(5), parsed.presetName)) return false;
        } else if (line.starts_with("feel|")) {
            if (!parseFeelLine(line, parsed.feel)) return false;
        } else if (line.starts_with("slot|")) {
            SlotState slot;
            const SlotParse sp = parseSlotLine(line, slot);
            if (sp == SlotParse::Invalid) return false;
            if (sp == SlotParse::Ok) {
                if (parsed.slots.size() >= kMaxChainSlots) return false;
                parsed.slots.push_back(std::move(slot));
            }
        } else {
            return false;
        }
    }
    if (parsed.slots.empty()) return false;
    out = std::move(parsed);
    return true;
}

std::string serializeSlot(const SlotState& slot)
{
    std::string out(kSlotPrefix);
    out += '\n';
    appendSlotLine(out, slot);
    return out;
}

bool parseSlot(std::string_view text, SlotState& out)
{
    const auto lines = splitLines(text);
    if (lines.size() != 2 || lines[0] != kSlotPrefix) return false;
    SlotState parsed;
    if (parseSlotLine(lines[1], parsed) != SlotParse::Ok) return false;
    out = std::move(parsed);
    return true;
}

std::string serializeStepsPage(const Sequence& seq, int32_t pageStart)
{
    const int32_t len = std::clamp(seq.length, 1, Sequence::capacity);
    const int32_t start = std::clamp(pageStart, 0, len - 1);
    const int32_t count = std::clamp(len - start, 1, kPageSize);
    std::string out(kStepsPrefix);
    out += '\n';
    out += "count=";
    out += std::to_string(count);
    out += '\n';
    for (int32_t i = 0; i < count; ++i) {
        const Hit& h = seq.hits[static_cast<size_t>(start + i)];
        out += std::to_string(h.note) + ',' + std::to_string(h.accent) + ',' + std::to_string(h.level) + ','
            + std::to_string(h.gate) + ',' + std::to_string(h.octave) + ',' + std::to_string(h.divisions) + '\n';
    }
    return out;
}

bool parseStepsPage(std::string_view text, StepsPage& out)
{
    const auto lines = splitLines(text);
    if (lines.size() < 3 || lines[0] != kStepsPrefix) return false;
    if (!lines[1].starts_with("count=")) return false;
    int32_t count = 0;
    if (!parseIntRange(lines[1].substr(6), 1, kPageSize, count)) return false;
    if (lines.size() != static_cast<size_t>(2 + count)) return false;

    StepsPage parsed;
    parsed.hits.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i) {
        const auto fields = splitUnescaped(lines[static_cast<size_t>(2 + i)], ',');
        if (fields.size() != 6) return false;
        Hit h;
        if (!parseIntRange(fields[0], 0, 8, h.note) ||
            !parseIntRange(fields[1], 0, 1, h.accent) ||
            !parseIntRange(fields[2], 10, 150, h.level) ||
            !parseIntRange(fields[3], 0, 100, h.gate) ||
            !parseIntRange(fields[4], -2, 2, h.octave) ||
            !parseIntRange(fields[5], 1, 4, h.divisions)) {
            return false;
        }
        parsed.hits.push_back(h);
    }
    out = std::move(parsed);
    return true;
}

int32_t applyStepsPage(Sequence& target, int32_t pageStart, const StepsPage& page)
{
    const int32_t len = std::clamp(target.length, 1, Sequence::capacity);
    if (pageStart < 0 || pageStart >= len || page.hits.empty()) return 0;
    const int32_t count = (std::min)({ static_cast<int32_t>(page.hits.size()), kPageSize, len - pageStart });
    for (int32_t i = 0; i < count; ++i) {
        target.hits[static_cast<size_t>(pageStart + i)] = page.hits[static_cast<size_t>(i)];
    }
    return count;
}

std::string serializePresets(const std::vector<ChainPreset>& presets)
{
    std::string out(kPresetsPrefix);
    out += '\n';
    for (const ChainPreset& p : presets) {
        if (p.name.empty() || p.chain.slots.empty()) continue;
        out += "preset|name=";
        out += escapeField(p.name);
        out += '\n';
        appendChainBody(out, p.chain);
    }
    return out;
}

bool parsePresets(std::string_view text, std::vector<ChainPreset>& out)
{
    const auto lines = splitLines(text);
    if (lines.empty() || lines[0] != kPresetsPrefix) return false;

    std::vector<ChainPreset> parsed;
    bool inPreset = false;
    ChainPreset cur;

    const auto flush = [&]() {
        if (inPreset && !cur.name.empty() && !cur.chain.slots.empty()) {
            cur.chain.presetName = cur.name;
            parsed.push_back(std::move(cur));
        }
        cur = {};
        inPreset = false;
    };

    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string_view line = lines[i];
        if (line.empty()) continue;
        if (line.starts_with("preset|name=")) {
            flush();
            if (!unescapeField(line.substr(12), cur.name)) return false;
            inPreset = true;
        } else if (line.starts_with("feel|")) {
            if (!inPreset || !parseFeelLine(line, cur.chain.feel)) return false;
        } else if (line.starts_with("slot|")) {
            if (!inPreset) return false;
            SlotState slot;
            const SlotParse sp = parseSlotLine(line, slot);
            if (sp == SlotParse::Invalid) return false;
            if (sp == SlotParse::Ok && cur.chain.slots.size() < kMaxChainSlots) {
                cur.chain.slots.push_back(std::move(slot));
            }
        } else {
            return false;
        }
    }
    flush();
    out = std::move(parsed);
    return true;
}

const ChainPreset* findPreset(const std::vector<ChainPreset>& presets, std::string_view name)
{
    for (const ChainPreset& p : presets) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

ChainPreset* findPreset(std::vector<ChainPreset>& presets, std::string_view name)
{
    for (ChainPreset& p : presets) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

bool upsertPreset(std::vector<ChainPreset>& presets, std::string_view name, const ChainState& chain)
{
    const std::string_view trimmed = trimAscii(name);
    if (trimmed.empty() || chain.slots.empty()) return false;
    ChainState copy = chain;
    copy.presetName = std::string(trimmed);
    if (ChainPreset* existing = findPreset(presets, trimmed)) {
        existing->chain = std::move(copy);
        return true;
    }
    presets.push_back({ std::string(trimmed), std::move(copy) });
    return true;
}

bool renamePreset(std::vector<ChainPreset>& presets, std::string_view oldName, std::string_view newName)
{
    const std::string_view trimmedOld = trimAscii(oldName);
    const std::string_view trimmedNew = trimAscii(newName);
    if (trimmedOld.empty() || trimmedNew.empty()) return false;
    ChainPreset* target = findPreset(presets, trimmedOld);
    if (!target) return false;
    if (trimmedNew != trimmedOld && findPreset(presets, trimmedNew) != nullptr) return false;
    target->name = std::string(trimmedNew);
    target->chain.presetName = target->name;
    return true;
}

bool deletePreset(std::vector<ChainPreset>& presets, std::string_view name)
{
    const size_t before = presets.size();
    std::erase_if(presets, [&](const ChainPreset& p) { return p.name == name; });
    return presets.size() != before;
}

bool chainsEqual(const ChainState& a, const ChainState& b)
{
    if (a.slots.size() != b.slots.size()) return false;
    for (size_t i = 0; i < 3; ++i) {
        const double va = validValue(kFeel[i], i == 0 ? a.feel.timing : i == 1 ? a.feel.length : a.feel.velocity);
        const double vb = validValue(kFeel[i], i == 0 ? b.feel.timing : i == 1 ? b.feel.length : b.feel.velocity);
        if (std::fabs(va - vb) > 1e-9) return false;
    }
    for (size_t i = 0; i < a.slots.size(); ++i) {
        const SlotState& sa = a.slots[i];
        const SlotState& sb = b.slots[i];
        if (sa.effectId != sb.effectId || sa.bypassed != sb.bypassed) return false;
        const Effect* e = findEffect(sa.effectId);
        if (!e) return false;
        for (size_t ci = 0; ci < e->controls.size(); ++ci) {
            const double ra = ci < sa.values.size() ? sa.values[ci] : e->controls[ci].initial;
            const double rb = ci < sb.values.size() ? sb.values[ci] : e->controls[ci].initial;
            if (std::fabs(validValue(e->controls[ci], ra) - validValue(e->controls[ci], rb)) > 1e-9) return false;
        }
        if (usesSequence(sa.effectId)) {
            if (sa.sequence.enabled != sb.sequence.enabled) return false;
            if (sa.sequence.enabled && !(sa.sequence == sb.sequence)) return false;
        }
        if (usesEnvelope(sa.effectId)) {
            if (!(sa.envelope == sb.envelope)) return false;
        }
    }
    return true;
}

ChainState migrateLegacy(std::string_view legacyText,
                         std::string_view chopSeqText,
                         std::string_view arpSeqText,
                         std::string_view shapeEnvText,
                         std::string_view velEnvText,
                         std::string_view warpEnvText)
{
    EffectMemory mem;
    if (!legacyText.empty()) mem.read(legacyText);
    const Effect& cur = mem.current();
    SlotState slot = makeSlotState(cur.id);
    slot.values = mem.values(cur);

    if (slot.effectId == "chop") {
        slot.sequence = Sequence::make(false, slot.values[0]);
        if (!chopSeqText.empty()) slot.sequence.read(chopSeqText);
    } else if (slot.effectId == "arp") {
        slot.sequence = Sequence::make(true, 0.0);
        if (!arpSeqText.empty()) slot.sequence.read(arpSeqText);
    } else if (slot.effectId == "shape" && !shapeEnvText.empty()) {
        slot.envelope.read(shapeEnvText);
    } else if (slot.effectId == "velocity" && !velEnvText.empty()) {
        slot.envelope.read(velEnvText);
    } else if (slot.effectId == "warp" && !warpEnvText.empty()) {
        slot.envelope.read(warpEnvText);
    }

    ChainState chain;
    chain.slots.push_back(std::move(slot));
    chain.feel = mem.feel();
    return chain;
}

} // namespace cuantify::fx
