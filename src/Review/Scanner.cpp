#include "Scanner.h"
#include "ProjectTools.h"
#include "ScannerPlatform.h"
#include <climits>
#include <cwctype>
#include <cstdio>
#include "tinyxml2.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <regex>
#include <vector>

namespace fs = std::filesystem;
using namespace tinyxml2;
using namespace std::string_literals;
using namespace ReviewPlatform;

namespace
{
using Element = const XMLElement*;
std::string attr(Element e, const char* key)
{
    auto p = e ? e->Attribute(key) : nullptr;
    return p ? p : "";
}
Element     child(Element e, const char* key) { return e ? e->FirstChildElement(key) : nullptr; }
auto        pos(Element e) { return std::pair{e->IntAttribute("linenr"), e->IntAttribute("column")}; }
std::string read(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void load(tinyxml2::XMLDocument& xml, const fs::path& path)
{
    auto bytes = read(path);
    if (xml.Parse(bytes.data(), bytes.size()) != XML_SUCCESS)
        throw std::runtime_error("Incomplete Cppcheck XML");
}
using Ranges = std::map<fs::path, std::vector<std::pair<int, int>>>;
std::wstring lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return std::towlower(c); });
    return s;
}
std::vector<fs::path> files(const fs::path& root, const TempDirectory& temp, const std::atomic_bool& stop, bool& inGit, Ranges& edits)
{
    auto gitPath = gitExecutable();
    auto git = [&](std::vector<fs::path> args) {
        args.insert(args.begin(), {"-c", "core.quotepath=false"});
        return run(gitPath, args, root, temp.path / "log", stop);
    };
    inGit = !gitPath.empty() && git({"rev-parse", "--is-inside-work-tree"}).output.starts_with("true");
    std::set<fs::path>                  entries;
    static const std::set<std::wstring> ext = {L".c", L".cc", L".cpp", L".cxx", L".h", L".hh", L".hpp", L".hxx", L".inl", L".ipp", L".ixx", L".cppm"};
    auto add = [&](const fs::path& file) {
        auto extension = lower(displayPath(file.extension()));
        if ((ext.contains(extension) || file.extension() == ".rs" || file.extension() == ".go") && fs::is_regular_file(root / file))
            entries.insert(file);
    };
    if (inGit)
    {
        const bool unborn = git({"rev-parse", "--verify", "HEAD"}).code != 0;
        for (bool untracked : {false, true})
        {
            auto result = (untracked ? git({"ls-files", "--others", "--exclude-standard", "-z", "--", "."}) : git({"ls-files", "--cached", "-z", "--", "."}));
            if (result.code)
                throw std::runtime_error("Git file listing failed");
            std::istringstream input(result.output);
            std::string        name;
            while (std::getline(input, name, '\0'))
            {
                auto f = fs::u8path(name);
                add(f);
                if (untracked || unborn)
                    edits[f].emplace_back(1, INT_MAX);
            }
        }
        if (!unborn)
        {
            auto result = git({"diff", "--relative", "--no-ext-diff", "--no-textconv", "--no-color", "--no-renames", "--unified=0", "HEAD", "--", "."});
            if (result.code)
                throw std::runtime_error("Git diff failed");
            std::istringstream input(result.output);
            std::string        line;
            fs::path           f;
            while (std::getline(input, line))
            {
                if (line.starts_with("diff --git "))
                    f.clear();
                else if (f.empty() && line.starts_with("+++ b/"))
                {
                    line.erase(line.find_last_not_of("\r\t") + 1);
                    f = fs::u8path(line.substr(6));
                }
                else if (!f.empty() && line.starts_with("@@ "))
                {
                    auto plus = line.find(" +");
                    if (plus == line.npos)
                        continue;
                    int first = 0, count = 1;
                    if (std::sscanf(line.c_str() + plus, " +%d,%d", &first, &count) >= 1)
                        edits[f].emplace_back(first, first + std::max(0, count - 1));
                }
            }
        }
    }
    else
    {
        static const std::set<std::wstring> excluded = {L".git", L".vs", L".cache", L"bin", L"obj", L"build", L"packages", L"node_modules", L"target", L"vendor", L"third-party"};
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied), end; it != end && !stop; ++it)
        {
            if (it->is_directory())
            {
                if (excluded.contains(lower(displayPath(it->path().filename()))) || skipDirectory(it->path()))
                    it.disable_recursion_pending();
            }
            else
                add(it->path().lexically_relative(root));
        }
    }
    std::vector<fs::path> all(entries.begin(), entries.end());
    std::stable_partition(all.begin(), all.end(), [&](const auto& f) { return edits.contains(f); });
    return all;
}
struct Analysis
{
    const fs::path&              file;
    const fs::path&              copy;
    bool                         inGit;
    const Ranges&                edits;
    const Report&                report;
    std::map<std::string, Spot>& bodies;
    Spot                         spot(std::wstring name, int line, int end) const
    {
        bool changed = !inGit;
        auto found   = edits.find(file);
        if (found != edits.end())
            for (auto [a, b] : found->second)
                changed |= a <= end && b >= line;
        return {file, line, end, std::move(name), changed};
    }
    bool primary(Element e) const { return samePath(fs::u8path(attr(e, "file")).make_preferred(), copy); }
    void diagnostics(const fs::path& path)
    {
        tinyxml2::XMLDocument xml;
        load(xml, path);
        bool invalid = false;
        for (auto e = child(child(xml.RootElement(), "errors"), "error"); e; e = e->NextSiblingElement("error"))
        {
            auto id = attr(e, "id");
            invalid |= id == "syntaxError" || id == "internalError";
            static const std::set<std::string> keep = {"duplicateBranch", "duplicateExpression", "knownConditionTrueFalse", "uninitvar", "nullPointer"};
            if (attr(e, "severity") != "error" && !keep.contains(id))
                continue;
            for (auto loc = child(e, "location"); loc; loc = loc->NextSiblingElement("location"))
                if (primary(loc))
                {
                    int line = loc->IntAttribute("line", 1);
                    report({L"Cppcheck", Wide(id + "  " + attr(e, "msg")), spot(Wide(id), line, line)});
                    break;
                }
        }
        if (invalid)
            throw std::runtime_error("Cppcheck could not parse file");
    }
    void analyze(const std::atomic_bool& stop)
    {
        tinyxml2::XMLDocument xml;
        load(xml, fs::path(copy) += ".dump");
        auto dump = child(xml.RootElement(), "dump");
        if (!dump)
            throw std::runtime_error("No parsed configuration");
        using Position = std::pair<int, int>;
        std::map<Position, std::string> raw;
        std::map<Position, Element> variables;
        std::map<std::string, Element>  ids;
        for (auto t = child(child(xml.RootElement(), "rawtokens"), "tok"); t; t = t->NextSiblingElement("tok"))
        {
            auto value = attr(t, "str");
            if (attr(t, "fileIndex") == "0" && !value.starts_with("//") && !value.starts_with("/*"))
                raw[pos(t)] = value;
        }
        for (auto t = child(child(dump, "tokenlist"), "token"); t; t = t->NextSiblingElement("token"))
            if (primary(t))
            {
                ids[attr(t, "id")] = t;
                if (t->Attribute("variable"))
                    variables[pos(t)] = t;
            }
        auto                            lookup = [&](Element e, const char* key) -> Element {auto it=ids.find(attr(e,key));return it==ids.end()?nullptr:it->second; };
        std::map<Position, std::string> declarations;
        for (auto v = child(child(dump, "variables"), "var"); v; v = v->NextSiblingElement("var"))
            if (attr(v, "access") == "Argument" || attr(v, "access") == "Local")
                if (auto name = lookup(v, "nameToken"))
                    declarations[pos(name)] = attr(v, "id");
        static const std::regex routine("^(?:0[xX]0*[01]|0[bB]0*[01]|0*[01])(?:\\.0*)?[uUlLfF]*$");
        for (auto [id, t] : ids)
        {
            if (stop)
                return;
            if (attr(t, "type") != "number" || t->Attribute("macroName"))
                continue;
            auto parent = lookup(t, "astParent");
            if (attr(parent, "isComparisonOp") != "true")
                continue;
            auto it = raw.find(pos(t));
            if (it == raw.end() || it->second.empty() || !isdigit(static_cast<unsigned char>(it->second[0])) || std::regex_match(it->second, routine))
                continue;
            while ((parent = lookup(parent, "astParent")))
            {
                auto kw = attr(lookup(parent, "astOperand1"), "str");
                if (attr(parent, "str") == "(" && (kw == "if" || kw == "while" || kw == "for"))
                {
                    auto line = pos(t).first;
                    report({L"Magic number", L"Literal " + Wide(it->second) + L" in a condition", spot(Wide(it->second), line, line)});
                    break;
                }
            }
        }
        for (auto s = child(child(dump, "scopes"), "scope"); s && !stop; s = s->NextSiblingElement("scope"))
        {
            if (attr(s, "type") != "Function")
                continue;
            auto start = lookup(s, "bodyStart"), end = lookup(s, "bodyEnd");
            if (!start || !end || pos(end) < pos(start))
                continue;
            auto a = raw.find(pos(start)), b = raw.find(pos(end));
            if (a == raw.end() || b == raw.end() || a->second != "{" || b->second != "}")
                continue;
            auto                       decl  = lookup(s, "classDef");
            auto                       begin = pos(decl ? decl : start);
            std::map<std::string, int> names;
            for (auto i = declarations.lower_bound(begin); i != declarations.end() && i->first <= pos(end); ++i)
                names.emplace(i->second, static_cast<int>(names.size()));
            std::string signature;
            int         count = 0;
            for (auto i = a; i != std::next(b); ++i)
            {
                auto value = i->second;
                auto var   = variables.find(i->first);
                if (var != variables.end() && value == attr(var->second, "str"))
                {
                    auto name = names.find(attr(var->second, "variable"));
                    if (name != names.end())
                        value = "@" + std::to_string(name->second);
                }
                signature += std::to_string(value.size()) + ":" + value;
                ++count;
            }
            if (count < 13)
                continue;
            auto current        = spot(Wide(attr(s, "className")), begin.first, pos(end).first);
            // Retain a fixed-size fingerprint per function across the workspace.
            auto digest = fingerprint(signature);
            auto [entry, added] = bodies.emplace(std::move(digest), current);
            if (!added)
            {
                auto other = entry->second;
                if (other.changed || !current.changed)
                    std::swap(current, other);
                entry->second = current;
                report({L"Possible duplicate", current.name + L" / " + other.name, current, other});
            }
        }
    }
};
} // namespace
std::wstring Scan(const fs::path& root, const fs::path& engine, const std::atomic_bool& stop, bool& inGit, const Report& report, const Status& status)
{
    TempDirectory temp;
    Ranges edits;
    auto   all   = files(root, temp, stop, inGit, edits);
    std::set<fs::path> projects;
    std::erase_if(all, [&](const fs::path& file) {
        if (file.extension() != ".rs" && file.extension() != ".go") return false;
        auto manifest = file.extension() == ".rs" ? "Cargo.toml" : "go.mod";
        for (auto dir = file.parent_path();; dir = dir.parent_path())
        {
            if (fs::is_regular_file(root / dir / manifest))
            {
                projects.insert(dir / manifest);
                return true;
            }
            if (dir.empty()) break;
        }
        projects.insert(file);
        return true;
    });
    bool   cOnly = std::all_of(all.begin(), all.end(), [](auto& f) {auto e=lower(displayPath(f.extension()));return e==L".c"||e==L".h"; }) &&
                 std::any_of(all.begin(), all.end(), [](auto& f) { return lower(displayPath(f.extension())) == L".c"; });
    size_t                      failed = 0, index = 0;
    std::wstring                reason;
    std::map<std::string, Spot> bodies;

    for (auto& f : all)
    {
        if (stop)
            break;
        status(L"Reviewing saved files  " + std::to_wstring(++index) + L"/" + std::to_wstring(all.size()) + L"   " + displayPath(f));
        auto original = root / f, copy = temp.path / (fs::path("source") += original.extension()), diag = temp.path / L"results.xml";
        try
        {
            if (!fs::is_regular_file(engine)) throw std::runtime_error("Cppcheck executable missing");
            fs::copy_file(original, copy, fs::copy_options::overwrite_existing);
            makeWritable(copy);
            auto ext     = lower(displayPath(f.extension()));
            auto sibling = original;
            sibling.replace_extension(L".c");
            bool c    = ext == L".c" || (ext == L".h" && (cOnly || fs::exists(sibling)));
            const std::vector<fs::path> args = {"--quiet", "--dump", "--max-configs=1", "--enable=warning,style",
                "--inconclusive", "--xml", "--xml-version=2", fs::path("--output-file=") += diag,
                c ? "--language=c" : "--language=c++", fs::path("-I") += original.parent_path(), fs::path("-I") += root, copy};
            if (run(engine, args, root, temp.path / L"log", stop).code)
                throw std::runtime_error("Cppcheck failed");
            Analysis analyze{f, copy, inGit, edits, report, bodies};
            analyze.diagnostics(diag);
            analyze.analyze(stop);
        }
        catch (const std::exception& e)
        {
            ++failed;
            reason = displayPath(f) + L": " + Wide(e.what());
        }
        for (auto& item : fs::directory_iterator(temp.path))
            fs::remove(item.path());
    }
    std::wstring projectSummary;
    std::set<std::pair<fs::path, std::wstring>> seen;
    for (const auto& project : projects)
    {
        if (stop) break;
        status(L"Reviewing " + displayPath(project));
        try
        {
            auto result = ReviewProject(root / project.parent_path(), project.filename(), temp.path / "output", stop, [&](Finding f) {
                f.first.file = f.first.file.lexically_relative(root);
                if (f.first.file.empty() || *f.first.file.begin() == "..") return;
                if (!seen.emplace(f.first.file, f.detail).second) return;
                f.first.changed = !inGit;
                auto ranges = edits.find(f.first.file);
                if (ranges != edits.end())
                    for (auto [a, b] : ranges->second)
                        if (a <= f.first.line && f.first.line <= b) f.first.changed = true;
                report(std::move(f));
            });
            if (!result.empty()) projectSummary += L"  " + displayPath(project) + L": " + result;
        }
        catch (const std::exception& e) { projectSummary += L"  " + displayPath(project) + L": " + Wide(e.what()); }
    }
    if (!projects.empty()) projectSummary = L"  Rust/Go targets reviewed: " + std::to_wstring(projects.size()) + projectSummary;
    return std::to_wstring(index - failed) + L" saved files reviewed" + (failed ? L"; " + std::to_wstring(failed) + L" incomplete. " + reason : L"") + projectSummary;
}

