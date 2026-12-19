#include <iostream>

#include <wx/dir.h>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/init.h>

#include "../ReporterFilterStore.h"
#include "../../../test/UnitTestCommon.h"

namespace
{

using Field = ReporterFilter::Field;
using Op = ReporterFilter::Op;

// A folder that doesn't exist yet, removed afterwards.
struct TempFolder
{
    wxString path;

    TempFolder()
    {
        path = wxFileName::CreateTempFileName("fdvfilters");
        wxRemoveFile(path);
    }
    ~TempFolder()
    {
        if (wxDir::Exists(path)) wxFileName::Rmdir(path, wxPATH_RMDIR_RECURSIVE);
    }
    wxString file(wxString const& name) const { return path + wxFILE_SEP_PATH + name; }
};

ReporterFilter::NamedSet filter(wxString const& name, wxString const& distance = "1000")
{
    return {name, "Testing", {{Field::DISTANCE, Op::LESS_THAN, distance}}};
}

void write(wxString const& path, wxString const& text)
{
    wxFFile file(path, "wb");
    file.Write(text, wxConvUTF8);
}

wxString names(ReporterFilterStore const& store)
{
    wxString result;
    for (auto& entry : store.getFilters()) result += entry.name + " ";
    return result;
}

bool savesOneFileEach()
{
    TempFolder folder;
    ReporterFilterStore store(folder.path);
    bool result = store.getFilters().empty() && !wxDir::Exists(folder.path);

    result &= store.save(filter("UKNET")) && store.save(filter("dx20", "3000"));
    result &= wxFileExists(folder.file("UKNET.fdvfilter")) && wxFileExists(folder.file("dx20.fdvfilter"));
    result &= names(store) == "dx20 UKNET ";

    ReporterFilterStore again(folder.path);
    auto found = again.find("dx20");
    result &= found != nullptr && found->description == "Testing" && found->conditions == filter("", "3000").conditions;
    result &= again.find("DX20") == nullptr && again.isNameTaken("DX20") && !again.isNameTaken("DX2");

    result &= store.remove("UKNET") && !wxFileExists(folder.file("UKNET.fdvfilter")) && names(store) == "dx20 ";
    result &= !store.remove("UKNET");
    return result;
}

bool renames()
{
    TempFolder folder;
    ReporterFilterStore store(folder.path);
    bool result = store.save(filter("UKNET"));

    result &= store.save(filter("NET", "500"), "UKNET") && names(store) == "NET ";
    result &= store.find("NET")->conditions[0].value == "500";

    // Only its case, and not at all.
    result &= store.save(filter("Net", "600"), "NET") && names(store) == "Net ";
    result &= store.save(filter("Net", "700"), "Net") && names(store) == "Net ";
    result &= store.find("Net")->conditions[0].value == "700";

    // Over one whose name is in another case, however that's given.
    result &= store.save(filter("NET", "800"), "NET") && names(store) == "NET ";
    result &= store.find("NET")->conditions[0].value == "800";
    result &= store.save(filter("Net", "700"), "Net") && names(store) == "Net ";

    // Another one, keeping the original.
    result &= store.save(filter("Other")) && names(store) == "Net Other ";
    return result;
}

bool refusesUnusableNames()
{
    bool result = true;
    for (auto name : {"", "  ", "a/b", "a\\b", "20m: DX", "what?", ".hidden", "dot.", "CON", "com1", "nul.x",
                      "1234567890123456789012345"})
    {
        if (ReporterFilterStore::NameProblem(name).IsEmpty())
        {
            std::cout << "[" << name << " was allowed] ";
            result = false;
        }
    }
    for (auto name : {"UK NET", "DX20", "Near (km)", "v1.5", "COMMON", "Net & friends", "123456789012345678901234"})
    {
        if (!ReporterFilterStore::NameProblem(name).IsEmpty())
        {
            std::cout << "[" << name << " wasn't allowed] ";
            result = false;
        }
    }
    TempFolder folder;
    ReporterFilterStore store(folder.path);
    result &= !store.save(filter("../escape"));
    return result;
}

bool addsExamplesOnlyWhereMissing()
{
    TempFolder folder;
    ReporterFilterStore store(folder.path);
    bool result = store.addExamples(true) && names(store) == "Near NoRX TX30 ";
    result &= store.find("NoRX")->example;

    // One that's been edited is the user's own, and stays; one that's been
    // deleted comes back.
    result &= store.save(filter("Near", "50"), "Near") && !store.find("Near")->example;
    result &= store.remove("TX30") && store.addExamples(true) && names(store) == "Near NoRX TX30 ";
    result &= store.find("Near")->conditions[0].value == "50" && !store.find("Near")->example;
    return result;
}

bool leavesOutFilesItCannotUse()
{
    TempFolder folder;
    ReporterFilterStore store(folder.path);
    bool result = store.save(filter("Good"));
    const wxString header = "FreeDV Reporter Saved Filter 1\n";
    write(folder.file("text.fdvfilter"), "hello");
    write(folder.file("later.fdvfilter"), header + "name=later\nstatus|is|TX\nantenna|is|yagi\n");
    write(folder.file("far.fdvfilter"), header + "name=far\ndistance|less_than|far\n");
    write(folder.file("none.fdvfilter"), header + "name=none\n");
    write(folder.file("readme.txt"), "not a filter");

    // The file's name is the one that counts, if it's been copied in.
    write(folder.file("Copied.FDVFILTER"), header + "name=Something else\nstatus|is|TX\n");
    store.reload();
    result &= names(store) == "Copied Good " && store.getUnusableFiles().size() == 4;
    result &= store.isNameTaken("later");

    ReporterFilter::NamedSet read;
    wxString problem;
    result &= !ReporterFilterStore::Read(folder.file("later.fdvfilter"), read, problem);
    result &= problem.Contains("antenna|is|yagi");
    result &= !ReporterFilterStore::Read(folder.file("far.fdvfilter"), read, problem) && problem.Contains("far");
    result &= !ReporterFilterStore::Read(folder.file("missing.fdvfilter"), read, problem) && !problem.IsEmpty();
    result &= ReporterFilterStore::Read(folder.file("Copied.FDVFILTER"), read, problem);
    result &= read.name == "Something else" && problem.IsEmpty();
    return result;
}

bool saysWhenItCannotWrite()
{
    // The "folder" is a file.
    TempFolder folder;
    write(folder.path, "in the way");
    ReporterFilterStore store(folder.path);
    bool result = !store.save(filter("UKNET")) && !store.addExamples(true) && store.getFilters().empty();
    wxRemoveFile(folder.path);
    return result;
}

} // namespace

int main()
{
    wxInitializer initializer;
    if (!initializer.IsOk())
    {
        std::cout << "Could not initialize wxWidgets" << std::endl;
        return -1;
    }

    executeTestCase("savesOneFileEach", savesOneFileEach);
    executeTestCase("renames", renames);
    executeTestCase("refusesUnusableNames", refusesUnusableNames);
    executeTestCase("addsExamplesOnlyWhereMissing", addsExamplesOnlyWhereMissing);
    executeTestCase("leavesOutFilesItCannotUse", leavesOutFilesItCannotUse);
    executeTestCase("saysWhenItCannotWrite", saysWhenItCannotWrite);

    return testResult();
}
