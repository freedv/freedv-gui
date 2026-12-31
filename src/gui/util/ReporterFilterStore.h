//=========================================================================
// Name:            ReporterFilterStore.h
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
#ifndef REPORTER_FILTER_STORE_H
#define REPORTER_FILTER_STORE_H

#include <vector>

#include <wx/string.h>

#include "ReporterFilter.h"

// A filter's name is its file's name ("DX20" is DX20.fdvfilter), so copying
// a file into the folder is enough to add one. Names that differ only in
// case count as the same one, as they're the same file on Windows and macOS.
class ReporterFilterStore
{
public:
    static constexpr int MAX_NAME_LENGTH = 24;
    static constexpr int MAX_DESCRIPTION_LENGTH = 60;
    static const char* const FILE_EXTENSION; // without the dot

    // Reads what's in the folder, if it exists.
    explicit ReporterFilterStore(wxString const& folder);

    wxString const& getFolder() const { return folder_; }

    // In alphabetical order.
    std::vector<ReporterFilter::NamedSet> const& getFilters() const { return filters_; }
    const ReporterFilter::NamedSet* find(wxString const& name) const;

    // Files that look like filters but couldn't be used.
    std::vector<wxString> const& getUnusableFiles() const { return unusable_; }

    void reload();

    // The units the examples' descriptions are shown in (see
    // ReporterFilter::UpdateExampleDescription()). Their files aren't changed.
    void setMetricDistances(bool metricDistances);

    // Whether a name's file is there already, usable or not.
    bool isNameTaken(wxString const& name) const;

    // What's wrong with a name (e.g. a character file names can't have), or
    // empty if nothing is.
    static wxString NameProblem(wxString const& name);

    // Writes a filter. If it replaces one with another name, that one's
    // removed: it's been renamed. False (changing nothing) if the file can't
    // be written.
    bool save(ReporterFilter::NamedSet const& filter, wxString const& replacing = wxEmptyString);
    bool remove(wxString const& name);

    // Adds the examples whose names aren't taken. False if any couldn't be
    // written.
    bool addExamples(bool metricDistances);

    // Reads and writes one file anywhere, for importing and exporting. If it
    // can't be used, read() puts why in problem.
    static bool Read(wxString const& path, ReporterFilter::NamedSet& filter, wxString& problem);
    static bool Write(wxString const& path, ReporterFilter::NamedSet const& filter);

private:
    wxString folder_;
    std::vector<ReporterFilter::NamedSet> filters_;
    std::vector<wxString> unusable_;
    bool metricDistances_ = true;

    wxString pathFor_(wxString const& name) const;

    // The file with a name, whatever its case; empty if there isn't one.
    wxString existingPathFor_(wxString const& name) const;
};

#endif // REPORTER_FILTER_STORE_H
