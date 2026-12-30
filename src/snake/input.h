/* What the iDrive controller can say. IN_OPTION: MENU or OPTION. IN_LEAVE: BACK or COM. */
#ifndef INPUT_H
#define INPUT_H
enum input_kind { IN_ROTATE, IN_PUSH, IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT, IN_NAV, IN_MEDIA, IN_OPTION, IN_MAP, IN_LEAVE, IN_RELEASE_ALL };
struct input_event { enum input_kind kind; int value; /* detents (+ clockwise), or 1 down / 0 up */ };
#endif
