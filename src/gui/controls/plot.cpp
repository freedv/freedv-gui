//==========================================================================
// Name:            plot.cpp
// Purpose:         Implements simple wxWidgets application with GUI.
// Created:         Apr. 9, 2012
// Authors:         David Rowe, David Witten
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
#include <string.h>
#include <algorithm>

#include <wx/wx.h>
#include <wx/app.h>
#include <wx/graphics.h>
#if defined(_WIN32)
#include <wx/rawbmp.h>
#include <wx/msw/wrapwin.h>
#endif // defined(_WIN32)

#include "defines.h"

#include "plot.h"

#if defined(__APPLE__)
extern void GivePlotOwnLayer(wxWindow* window); // plot_osx.mm
#endif // defined(__APPLE__)

BEGIN_EVENT_TABLE(PlotPanel, wxPanel)
    EVT_PAINT           (PlotPanel::OnPaint)
    EVT_MOTION          (PlotPanel::OnMouseMove)
    EVT_LEFT_DOWN       (PlotPanel::OnMouseLeftDown)
    EVT_LEFT_UP         (PlotPanel::OnMouseLeftUp)
    EVT_RIGHT_DOWN      (PlotPanel::OnMouseRightDown)
    EVT_MOUSEWHEEL      (PlotPanel::OnMouseWheelMoved)
    EVT_SIZE            (PlotPanel::OnSize)
    EVT_SHOW            (PlotPanel::OnShow)
END_EVENT_TABLE()
        
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
// Class PlotPanel(wxFrame* parent) : wxPanel(parent)
//
// @class $(Name)
// @author $(User)
// @date $(Date)
// @file $(CurrentFileName).$(CurrentFileExt)
// @brief
//
//-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=--=-=-=-=
PlotPanel::PlotPanel(wxWindow* parent, const char* plotName) : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL, plotName)
{
    WXWIDGETS_SET_LAYOUT_DIRECTION;
    
    m_firstPass         = true;
    m_line_color        = 0;
    m_newdata           = false;
    m_clip              = false;
    m_use_bitmap        = true;
    m_rubberBand        = false;
    m_mouseDown         = false;
    sync_               = false;
    mistuneState_       = MistuneState::UNKNOWN;
    m_penShortDash      = wxPen(wxColor(0xA0, 0xA0, 0xA0), 1, wxPENSTYLE_SHORT_DASH);
    m_penDotDash        = wxPen(wxColor(0xD0, 0xD0, 0xD0), 1, wxPENSTYLE_DOT_DASH);
    m_penSolid          = wxPen(wxColor(0x00, 0x00, 0x00), 1, wxPENSTYLE_SOLID);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_label_size = 10.0;

#if defined(__APPLE__)
    GivePlotOwnLayer(this);
#endif // defined(__APPLE__)
}

//-------------------------------------------------------------------------
// drawTuningIndicator_()
//-------------------------------------------------------------------------
void PlotPanel::drawTuningIndicator_(wxGraphicsContext* ctx, float rxFreqHz, float freqHzToPx, int dataX0)
{
    float verticalBarLength = PLOT_BORDER + YBOTTOM_TEXT_OFFSET + 5;

    float sum = 0.0;
    for (auto& f : rxOffsets_)
    {
        sum += f;
    }
    float averageOffset = rxOffsets_.size() == 0 ? 0 : sum / rxOffsets_.size();

    // get average offset and draw sync tuning line
    ctx->SetPen(wxPen(sync_ ? GREEN_COLOR : ORANGE_COLOR, 3));
    int x = (rxFreqHz + averageOffset) * freqHzToPx;
    x += dataX0;
    ctx->StrokeLine(x, 0, x, verticalBarLength);

    // If too high/low, draw the respective symbol next to the tuning line.
    wxString tuneSymbol;
    bool shiftLeft = false;

    switch (mistuneState_)
    {
        case MistuneState::TOO_HIGH:
            tuneSymbol = ">>>";
            shiftLeft = true;
            break;
        case MistuneState::TOO_LOW:
            tuneSymbol = "<<<";
            x += 10;
            break;
        default:
            break;
    }

    if (tuneSymbol != "")
    {
        // (CreateFont allocates, so only do it when something's drawn.)
        ctx->SetFont(ctx->CreateFont(GetFont(), sync_ ? GREEN_COLOR : ORANGE_COLOR));

        if (shiftLeft)
        {
            // Make sure symbol doesn't overlap the tuning line
            wxDouble width = 0;
            wxDouble height = 0;
            wxDouble descent = 0;
            wxDouble externalLeading = 0;
            ctx->GetTextExtent(tuneSymbol, &width, &height, &descent, &externalLeading);
            x -= 10 + width;
        }

        ctx->DrawText(tuneSymbol, x, 0);
    }

    // red rx tuning line
    ctx->SetPen(wxPen(RED_COLOR, 3));
    x = rxFreqHz * freqHzToPx;
    x += dataX0;
    ctx->StrokeLine(x, 0, x, 2 * verticalBarLength / 3);
}

//-------------------------------------------------------------------------
// ~PlotPanel()
//-------------------------------------------------------------------------
PlotPanel::~PlotPanel()
{
}

//-------------------------------------------------------------------------
// SetLabelSize()
//-------------------------------------------------------------------------
void PlotPanel::SetLabelSize(double size)
{
    m_label_size = size;
}

//-------------------------------------------------------------------------
// OnShow()
//-------------------------------------------------------------------------
void PlotPanel::OnShow(wxShowEvent&)
{
    this->Refresh();
}

//-------------------------------------------------------------------------
// OnMouseMove()
//-------------------------------------------------------------------------
void PlotPanel::OnMouseMove(wxMouseEvent&)
{
    // Default implementation is empty.
}

//-------------------------------------------------------------------------
// OnMouseLeftDown()
//-------------------------------------------------------------------------
void PlotPanel::OnMouseLeftDown(wxMouseEvent&)
{
    // Default implementation is empty.
}

//-------------------------------------------------------------------------
// OnMouseRightDown()
//-------------------------------------------------------------------------
void PlotPanel::OnMouseRightDown(wxMouseEvent&)
{
    // Default implementation is empty.
}

//-------------------------------------------------------------------------
// OnMouseWheelMoved()
//-------------------------------------------------------------------------
void PlotPanel::OnMouseWheelMoved(wxMouseEvent&)
{
    // Default implementation is empty.
}

//-------------------------------------------------------------------------
// OnMouseLeftUp()
//-------------------------------------------------------------------------
void PlotPanel::OnMouseLeftUp(wxMouseEvent&)
{
    m_mouseDown = false;
}

//-------------------------------------------------------------------------
// paintEvent()
//
// Called by the system of by wxWidgets when the panel needs
// to be redrawn. You can also trigger this call by calling
// Refresh()/Update().
//-------------------------------------------------------------------------
void PlotPanel::OnPaint(wxPaintEvent & evt)
{
#if defined(_WIN32)
    // Paint into our own 32bpp DIB rather than wxWidgets' shared 24bpp buffer. GDI+ can
    // only rasterize straight into 32bpp bitmaps; with 24bpp, each primitive went through
    // GDI in the kernel instead, which was a large share of the GUI thread while the plots
    // repaint during TX.
    wxSize bufferSize = GetClientSize();
    bufferSize.IncTo(wxSize(1, 1));
    if (!paintBuffer_.IsOk() || paintBuffer_.GetSize() != bufferSize)
    {
        paintBuffer_.Create(bufferSize, 32);

        // wxGDIPlusRenderer::CreateContext() makes the alpha channel of a 32bpp bitmap
        // opaque, then clears its "has alpha" flag again, so it would redo that for the
        // whole buffer on every paint. Do it once here and leave the flag set.
        wxAlphaPixelData data(paintBuffer_);
        if (data)
        {
            wxAlphaPixelData::Iterator p(data);
            for (int y = 0; y < data.GetHeight(); y++)
            {
                wxAlphaPixelData::Iterator rowStart = p;
                for (int x = 0; x < data.GetWidth(); x++, ++p)
                {
                    p.Alpha() = wxALPHA_OPAQUE;
                }
                p = rowStart;
                p.OffsetY(data, 1);
            }
        }
        paintBuffer_.UseAlpha();
    }
#if wxCHECK_VERSION(3, 2, 0)
    // Copy the buffer to the window ourselves (see the end of this function) rather than
    // with wxBufferedPaintDC: wxWidgets copies a DIB section with StretchDIBits() (or
    // AlphaBlend(), as this one has an alpha channel), which was slower than BitBlt().
    // The memory DC is set up the same way as wxBufferedPaintDC's, so that text is laid
    // out for the window's DPI.
    wxPaintDC paintDC(this);
    wxMemoryDC dc(&paintDC);
    dc.SelectObject(paintBuffer_);
    dc.GetImpl()->SetWindow(this);
    dc.CopyAttributes(paintDC);
    dc.GetImpl()->InheritAttributes(this);
#else
    wxBufferedPaintDC dc(this, paintBuffer_);
#endif // wxCHECK_VERSION(3, 2, 0)
#else
    wxAutoBufferedPaintDC dc(this);
#endif // defined(_WIN32)

    bool repaintDataOnly = !repaintAll_(evt);
    if (!repaintDataOnly)
    {
        // TBD -- move to wxGraphicsContext?
        dc.Clear();
    }
 
    wxGraphicsContext *gc = wxGraphicsContext::Create(dc);
    if (gc != nullptr)
    {
        gc->SetInterpolationQuality(wxINTERPOLATION_NONE);
        draw(gc, repaintDataOnly);
        delete gc;
    }

#if defined(_WIN32) && wxCHECK_VERSION(3, 2, 0)
    // Only the invalidated area needs copying (just the plot area for repaintDataOnly).
    wxRect update = GetUpdateRegion().GetBox().Intersect(wxRect(bufferSize));
    ::BitBlt((HDC)paintDC.GetHDC(), update.x, update.y, update.width, update.height,
             (HDC)dc.GetHDC(), update.x, update.y, SRCCOPY);
#endif // defined(_WIN32) && wxCHECK_VERSION(3, 2, 0)
}

