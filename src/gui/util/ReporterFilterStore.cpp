//=========================================================================
// Name:            ReporterFilterStore.cpp
// Purpose:         The FreeDV Reporter window's Saved Filters, kept as one
//                  small file each in a folder.
//
// Authors:         Barry Jackson
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
//  for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================
#include "ReporterFilterStore.h"

#include <algorithm>

#include <wx/dir.h>
#include <wx/ffile.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/log.h>

const char* const ReporterFilterStore::FILE_EXTENSION = "fdvfilter";

namespace
{

// Far more than any filter needs; anything bigger isn't one.
constexpr wxFileOffset MAX_FILE_SIZE = 64 * 1024;

// The filter files in a folder, as full paths.
std::vector<wxString> filterFiles(wxString const& folder)
{
    std::vector<wxString> paths;
    if (folder.IsEmpty() || !wxDir::Exists(folder)) return paths;

    wxLogNull noLog;
    wxDir dir(folder);
    if (!dir.IsOpened()) return paths;

    wxString fileName;
    for (bool found = dir.GetFirst(&fileName, wxEmptyString, wxDIR_FILES); found; found = dir.GetNext(&fileName))
    {
        wxFileName path(folder, fileName);
        if (path.GetExt().CmpNoCase(ReporterFilterStore::FILE_EXTENSION) == 0) paths.push_back(path.GetFullPath());
    }
    return paths;
}

// (Not GetName(): that'd be right too, but this says what's meant for a name
// with dots in it.)
wxString nameFromPath(wxString const& path)
{
    return wxFileName(path).GetFullName().BeforeLast('.');
}

} // namespace

ReporterFilterStore::ReporterFilterStore(wxString const& folder)
    : folder_(folder)
{
    reload();
}

void ReporterFilterStore::reload()
{
    filters_.clear();
    unusable_.clear();
    for (auto& path : filterFiles(folder_))
    {
        ReporterFilter::NamedSet filter;
        wxString problem;
        if (!Read(path, filter, problem))
        {
            unusable_.push_back(path);
            continue;
        }
        filter.name = nameFromPath(path);
        ReporterFilter::UpdateExampleDescription(filter, metricDistances_);
        filters_.push_back(filter);
    }
    std::sort(filters_.begin(), filters_.end(),
              [](ReporterFilter::NamedSet const& a, ReporterFilter::NamedSet const& b) {
                  int order = a.name.CmpNoCase(b.name);
                  return order != 0 ? order < 0 : a.name < b.name;
              });
}

void ReporterFilterStore::setMetricDistances(bool metricDistances)
{
    metricDistances_ = metricDistances;
    for (auto& filter : filters_)
    {
        ReporterFilter::UpdateExampleDescription(filter, metricDistances_);
    }
}

const ReporterFilter::NamedSet* ReporterFilterStore::find(wxString const& name) const
{
    for (auto& filter : filters_)
    {
        if (filter.name == name) return &filter;
    }
    return nullptr;
}

wxString ReporterFilterStore::pathFor_(wxString const& name) const
{
    return folder_ + wxFILE_SEP_PATH + name + "." + FILE_EXTENSION;
}

wxString ReporterFilterStore::existingPathFor_(wxString const& name) const
{
    wxString anyCase;
    for (auto& path : filterFiles(folder_))
    {
        wxString existing = nameFromPath(path);
        if (existing == name) return path;
        if (existing.CmpNoCase(name) == 0) anyCase = path;
    }
    return anyCase;
}

bool ReporterFilterStore::isNameTaken(wxString const& name) const
{
    return !existingPathFor_(name).IsEmpty();
}

wxString ReporterFilterStore::NameProblem(wxString const& name)
{
    if (name.Strip(wxString::both).IsEmpty()) return _("The filter needs a name.");
    if ((int)name.length() > MAX_NAME_LENGTH)
    {
        return wxString::Format(_("The name can have up to %d characters."), MAX_NAME_LENGTH);
    }

    // What Windows doesn't allow in a file's name, so that a filter can be
    // passed on to anyone.
    for (auto ch : name)
    {
        if (ch < 32 || ch == 127 || wxString("\\/:*?\"<>|").Find(ch) != wxNOT_FOUND)
        {
            return _("The name can't have any of these: \\ / : * ? \" < > |");
        }
    }
    if (name.StartsWith(".") || name.EndsWith(".")) return _("The name can't start or end with a dot.");

    wxString stem = name.BeforeFirst('.').Strip(wxString::both).Upper();
    bool reserved = stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
                    (stem.length() == 4 && (stem.StartsWith("COM") || stem.StartsWith("LPT")) && wxIsdigit(stem[3]));
    if (reserved) return _("Windows can't have a file with this name.");
    return wxEmptyString;
}

bool ReporterFilterStore::save(ReporterFilter::NamedSet const& filter, wxString const& replacing)
{
    if (!NameProblem(filter.name).IsEmpty()) return false;

    wxLogNull noLog;
    if (!wxDir::Exists(folder_) && !wxFileName::Mkdir(folder_, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) return false;

    // Only the case may be changing, which on some systems is the same file:
    // rename it first, so that the new name is the one kept.
    wxString target = pathFor_(filter.name);
    wxString old = replacing.IsEmpty() ? wxString() : existingPathFor_(replacing);
    wxString oldName = old.IsEmpty() ? wxString() : wxFileName(old).GetName(); // (its case may differ)
    bool sameButForCase = !old.IsEmpty() && oldName != filter.name && oldName.CmpNoCase(filter.name) == 0;
    if (sameButForCase && !wxRenameFile(old, target, true)) return false;

    if (!Write(target, filter))
    {
        if (sameButForCase) wxRenameFile(target, old, true);
        return false;
    }
    if (!old.IsEmpty() && !sameButForCase && oldName != filter.name) wxRemoveFile(old);
    reload();
    return true;
}

bool ReporterFilterStore::remove(wxString const& name)
{
    wxLogNull noLog;
    wxString path = existingPathFor_(name);
    bool removed = !path.IsEmpty() && wxRemoveFile(path);
    reload();
    return removed;
}

bool ReporterFilterStore::addExamples(bool metricDistances)
{
    bool result = true;
    for (auto& example : ReporterFilter::Examples(metricDistances))
    {
        if (!isNameTaken(example.name)) result &= save(example);
    }
    return result;
}

bool ReporterFilterStore::Read(wxString const& path, ReporterFilter::NamedSet& filter, wxString& problem)
{
    wxLogNull noLog;
    problem = wxString::Format(_("%s isn't a FreeDV Reporter filter."), path);

    wxFFile file(path, "rb");
    if (!file.IsOpened())
    {
        problem = wxString::Format(_("Couldn't read %s."), path);
        return false;
    }
    wxString text;
    if (file.Length() > MAX_FILE_SIZE || !file.ReadAll(&text, wxConvUTF8)) return false;

    ReporterFilter::NamedSet read;
    wxString unreadable;
    if (!ReporterFilter::Import(text, read, &unreadable))
    {
        if (!unreadable.IsEmpty())
        {
            // From a later version, say: using the rest would list more
            // than whoever made it meant.
            problem = wxString::Format(
                // TRANSLATORS: e.g. "net.fdvfilter can't be used: this version of FreeDV can't use its
                // condition "antenna|is|yagi"."
                _("%s can't be used: this version of FreeDV can't use its condition \"%s\"."), path, unreadable);
        }
        return false;
    }
    if (read.conditions.empty())
    {
        problem = wxString::Format(_("%s can't be used: it has no conditions."), path);
        return false;
    }
    for (auto& condition : read.conditions)
    {
        if (!ReporterFilter::IsUsable(condition))
        {
            problem = wxString::Format(
                // TRANSLATORS: e.g. "net.fdvfilter can't be used: its Distance condition has "far", which
                // isn't a number it can use."
                _("%s can't be used: its %s condition has \"%s\", which isn't a number it can use."), path,
                wxGetTranslation(ReporterFilter::FieldLabel(condition.field)), condition.value);
            return false;
        }
    }

    problem.Clear();
    filter = read;
    return true;
}

bool ReporterFilterStore::Write(wxString const& path, ReporterFilter::NamedSet const& filter)
{
    // Replaces the file only once it's all been written.
    wxLogNull noLog;
    wxTempFile file;
    return file.Open(path) && file.Write(ReporterFilter::Export(filter), wxConvUTF8) && file.Commit();
}
