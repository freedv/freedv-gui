//==========================================================================
// Name:            monitor_volume_adj.h
// Purpose:         Popup to allow adjustment of monitor volume
// Created:         Jul 12, 2024
// Authors:         Mooneer Salem
// 
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#ifndef __MONITOR_VOLUME_ADJ__
#define __MONITOR_VOLUME_ADJ__

#include <atomic>
#include <wx/popupwin.h>
#include <wx/slider.h>

#include "config/ConfigurationDataElement.h"

//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class MonitorVolumeAdjPopup
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
class MonitorVolumeAdjPopup : public wxPopupTransientWindow
{
    public:        
        MonitorVolumeAdjPopup( wxWindow* parent, ConfigurationDataElement<float>& configVal, std::atomic<float>& liveVal );
        ~MonitorVolumeAdjPopup();
        
    protected:
        void OnSliderAdjusted(wxCommandEvent& event);

        // Called once the user has clicked elsewhere.
        void OnDismiss() override;
        
    private:
        wxSlider* volumeSlider_;
        ConfigurationDataElement<float>& configVal_;
        std::atomic<float>& liveVal_; // copy read by the audio thread
};

#endif // __MONITOR_VOLUME_ADJ__
