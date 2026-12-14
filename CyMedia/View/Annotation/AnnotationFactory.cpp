#include "AnnotationFactory.h"

#include "Item_Point.h"
#include "Item_Rect.h"
#include "Item_Line.h"
#include "Item_Ellipse.h"
#include "Item_Polygon.h"

namespace CyMediaAnnotation {
    BaseItem* Factory::createBySceneDraw(CyMediaAnnotation::Type type, QPointF startPos, QPointF endPos) {
        BaseItem* item = nullptr;
        switch (type) {
            case CyMediaAnnotation::Type::Invalid:
                break;

            case CyMediaAnnotation::Type::Point: {
                item = new Item_Point();
            }break;
            case CyMediaAnnotation::Type::Rectangle: {
                item = new Item_Rect();
            }break;
            case CyMediaAnnotation::Type::Line: {
                item = new Item_Line();
            }break;
            case CyMediaAnnotation::Type::Ellipse: {
                item = new Item_Ellipse();
            }break;
            case CyMediaAnnotation::Type::Polygon: {
                item = new Item_Polygon();
            }break;

            default:
                break;
        }

        if (item) {
            item->setBoundingRectInScene(startPos.toPoint(), endPos.toPoint(), false);
        }
        return item;
    }

	CyMediaAnnotation::BaseItem* Factory::createItem(CyMediaAnnotation::Type type) {
		BaseItem* item = nullptr;
		switch (type) {
		    case CyMediaAnnotation::Type::Invalid:
			    break;

		    case CyMediaAnnotation::Type::Point: {
			    item = new Item_Point();
		    }break;
		    case CyMediaAnnotation::Type::Rectangle: {
			    item = new Item_Rect();
		    }break;
		    case CyMediaAnnotation::Type::Line: {
			    item = new Item_Line();
		    }break;
		    case CyMediaAnnotation::Type::Ellipse: {
			    item = new Item_Ellipse();
		    }break;
            case CyMediaAnnotation::Type::Polygon: {
                item = new Item_Polygon();
            }break;

		    default:
			    break;
		}

        return item;
	}

    bool Factory::requireDragThreshold(CyMediaAnnotation::Type type) {
        switch (type) {
            case CyMediaAnnotation::Invalid:
                return false;
            case CyMediaAnnotation::Rectangle:
            case CyMediaAnnotation::Line:
            case CyMediaAnnotation::Ellipse:
                return true;
            case CyMediaAnnotation::Point:
            case CyMediaAnnotation::Polygon:
                return false;
        }

        return false;
    }
}