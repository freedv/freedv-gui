//==========================================================================
// Name:            monitor_volume_adj.cpp
// Purpose:         Popup to allow adjustment of monitor volume
// Created:         Jul 12, 2024
// Authors:         Mooneer Salem
// 
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
//  License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#include <wx/app.h>
#include <wx/stattext.h>
#include <wx/sizer.h>
#include <wx/panel.h>
#include <wx/statbox.h>

#include "monitor_volume_adj.h"

MonitorVolumeAdjPopup::MonitorVolumeAdjPopup( wxWindow* parent, ConfigurationDataElement<float>& configVal, std::atomic<float>& liveVal )
    : wxPopupTransientWindow(parent)
    , configVal_(configVal)
    , liveVal_(liveVal)
{
    // XXX - FreeDV only supports English but makes a best effort to at least use regional formatting
    // for e.g. numbers. Thus, we only need to override layout direction.
    SetLayoutDirection(wxLayout_LeftToRight);
    
    wxStaticBoxSizer* mainSizer = new wxStaticBoxSizer(wxVERTICAL, this, _("Monitor volume (dB)"));
    
    volumeSlider_ = new wxSlider(mainSizer->GetStaticBox(), wxID_ANY, configVal, -40, 0, wxDefaultPosition, wxSize(250, -1), wxSL_AUTOTICKS | wxSL_LABELS);
    mainSizer->Add(volumeSlider_, 0, static_cast<int>(wxALL) | static_cast<int>(wxEXPAND), 2);
        
    SetSizerAndFit(mainSizer);
    Layout();
    
    // Link event handlers
    volumeSlider_->Connect(wxEVT_SLIDER, wxCommandEventHandler(MonitorVolumeAdjPopup::OnSliderAdjusted), NULL, this);
    
    // Make popup show up to the left of (and above) mouse cursor position
    wxPoint pt = wxGetMousePosition();
    wxSize sz = GetSize();
    pt -= wxPoint(sz.GetWidth(), sz.GetHeight());
    SetPosition( pt );
}

MonitorVolumeAdjPopup::~MonitorVolumeAdjPopup()
{
    volumeSlider_->Disconnect(wxEVT_SLIDER, wxCommandEventHandler(MonitorVolumeAdjPopup::OnSliderAdjusted), NULL, this);
}

void MonitorVolumeAdjPopup::OnDismiss()
{
    // A new one is created each time it's asked for, so this one's done
    // with (but is still in use by whatever's dismissing it).
    CallAfter([this]() {
        Destroy();
    });
}

void MonitorVolumeAdjPopup::OnSliderAdjusted(wxCommandEvent&)
{
    configVal_ = volumeSlider_->GetValue();
    liveVal_.store(configVal_, std::memory_order_release);
}
