//==========================================================================
// Name:            ColumnHeaderIcon_osx.mm
// Purpose:         An icon after a wxDataViewCtrl column heading's title, on
//                  macOS (see ColumnHeaderIcon.h).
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

#import <Cocoa/Cocoa.h>

#include <algorithm>

#include <wx/wx.h>
#include <wx/osx/core/cfstring.h>    // wxCFStringRef
#include <wx/osx/cocoa/dataview.h>   // wxDataViewColumnNativeData

#include "ColumnHeaderIcon.h"

namespace
{

// The icon at its size in points, with its 1x and 2x images, so it's sharp
// on Retina screens too.
NSImage* imageFromBundle_(wxBitmapBundle const& icon)
{
    wxSize size = icon.GetDefaultSize();
    NSImage* image = [[NSImage alloc] initWithSize:NSMakeSize(size.x, size.y)];
    for (double scale : {1.0, 2.0})
    {
        wxBitmap bitmap = icon.GetBitmap(size * scale);
        if (!bitmap.IsOk()) continue;
        for (NSImageRep* rep in [bitmap.GetNSImage() representations])
        {
            NSImageRep* copy = [[rep copy] autorelease];
            [copy setSize:NSMakeSize(size.x, size.y)];
            [image addRepresentation:copy];
        }
    }
    return [image autorelease];
}

// How much of a heading's width its title can't use. The heading keeps room
// on the right for the sort arrow, even while the column isn't sorted (the
// space from the arrow's left edge to the heading's right one), and a little
// on the left. Neither is in the cell's cellSize, which is what wxWidgets
// fits the column to.
CGFloat headingMargins_(NSTableHeaderCell* cell)
{
    constexpr CGFloat LEFT_MARGIN = 5;
    NSRect bounds = NSMakeRect(0, 0, 1000, 24);
    return NSMaxX(bounds) - NSMinX([cell sortIndicatorRectForBounds:bounds]) + LEFT_MARGIN;
}

} // namespace

void SetColumnHeaderIcon(wxDataViewColumn* column, wxBitmapBundle const& icon)
{
    NSTableColumn* nativeColumn = column->GetNativeData()->GetNativeColumnPtr();
    NSTableHeaderCell* cell = [nativeColumn headerCell];
    wxCFStringRef titleRef(column->GetTitle()); // (Owns the string: keep it for the whole function.)
    NSString* title = titleRef.AsNSString();

    // The title alone, which is also what the heading's width is measured
    // from when wxWidgets fits the column: that leaves the icon out.
    [cell setStringValue:title];
    [nativeColumn setMinWidth:column->GetMinWidth()];

    if (icon.IsOk())
    {
        // The heading's own font and alignment: an attributed string brings
        // its own, and the cell's are otherwise ignored.
        NSFont* font = [cell font];
        if (font == nil) font = [NSFont systemFontOfSize:[NSFont smallSystemFontSize]]; // (The headings' usual size.)
        NSMutableParagraphStyle* paragraph = [[NSMutableParagraphStyle alloc] init];
        [paragraph setAlignment:[cell alignment]];
        [paragraph setLineBreakMode:NSLineBreakByTruncatingTail];
        NSDictionary* attributes = @{
            NSFontAttributeName: font,
            NSParagraphStyleAttributeName: paragraph
        };

        // The icon at its size in points, sitting on the text's baseline and
        // centred on the capital letters' height.
        NSImage* image = imageFromBundle_(icon);
        NSSize size = [image size];
        NSTextAttachment* attachment = [[NSTextAttachment alloc] init];
        [attachment setImage:image];
        [attachment setBounds:NSMakeRect(0, ([font capHeight] - size.height) / 2, size.width, size.height)];

        NSMutableAttributedString* text =
            [[NSMutableAttributedString alloc] initWithString:[title stringByAppendingString:@" "] attributes:attributes];
        NSMutableAttributedString* iconText =
            [[NSMutableAttributedString alloc] initWithAttributedString:[NSAttributedString attributedStringWithAttachment:attachment]];
        [iconText addAttributes:attributes range:NSMakeRange(0, [iconText length])];
        [text appendAttributedString:iconText];

        // Room for the icon too, as the column's least width, so that neither
        // fitting nor dragging hides it. wxWidgets' own minimum (GetMinWidth())
        // is kept to go back to. The width's raised first: setMinWidth: raises
        // it too, but without the table knowing, so it'd still be drawn at
        // the old width.
        [cell setAttributedStringValue:text];
        CGFloat width = std::max<CGFloat>(ceil([text size].width + headingMargins_(cell)), column->GetMinWidth());
        if ([nativeColumn width] < width)
        {
            [nativeColumn setWidth:width];
        }
        [nativeColumn setMinWidth:width];

        // (Built without ARC: the cell keeps its own copy.)
        [iconText release];
        [text release];
        [attachment release];
        [paragraph release];
    }

    [[[nativeColumn tableView] headerView] setNeedsDisplay:YES];
}

bool HasColumnHeaderIcon(wxDataViewColumn* column)
{
    NSTableHeaderCell* cell = [column->GetNativeData()->GetNativeColumnPtr() headerCell];
    NSAttributedString* text = [cell attributedStringValue];
    __block bool found = false;
    [text enumerateAttribute:NSAttachmentAttributeName inRange:NSMakeRange(0, [text length]) options:0
                  usingBlock:^(id value, NSRange, BOOL* stop) { if (value != nil) { found = true; *stop = YES; } }];
    return found;
}
