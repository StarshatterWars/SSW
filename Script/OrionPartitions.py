"""Plan freestanding Orion sight screens in room-local centimetres."""

def screens(bounds, door, occupied):
    left, low, right, high = bounds
    x, y = door
    if right-left < 1450 or high-low < 960 or min(abs(y-low), abs(y-high)) > 100:
        return []
    if abs(x-(left+right)/2) > 100:
        return []
    direction = 1 if y < (low+high)/2 else -1
    result = []
    for side in (-1, 1):
        # Leave the central approach and the cross aisle open. Keep a
        # walkable gap around each end and on both faces of the screen.
        for length in (400, 340, 280, 220):
            for start in (145, 205, 265):
                ends = sorted((x+side*start, x+side*(start+length)))
                if ends[0] < left+120 or ends[1] > right-120:
                    continue
                for depth in (310, 360, 270, 410, 235, 450):
                    center = y + direction*depth
                    if abs(center-(low+high)/2) < 120 or min(center-low,high-center) < 200:
                        continue
                    if all(ends[0]-95 >= c or ends[1]+95 <= a or
                           center-104 >= d or center+104 <= b for a,b,c,d in occupied):
                        result.append((ends[0], center-9, ends[1], center+9))
                        break
                else:
                    continue
                break
            else:
                continue
            break
    return result

if __name__ == '__main__':
    # Run with stock Python before baking. Check both mirrored orientations.
    bounds = (-900, 0, 900, 1200)
    for door_y in (0, 1200):
        pair = screens(bounds, (0, door_y), [])
        assert len(pair) == 2
        for a,b,c,d in pair:
            assert d-b == 18 and (c <= -145 or a >= 145)
            assert abs(b+9-600) >= 120
        assert not screens(bounds, (0,door_y), [bounds])
        assert len(screens(bounds, (0,door_y), [(-900,0,0,1200)])) == 1
    assert not screens(bounds, (900,600), [])
    assert not screens((-400,0,400,800), (0,0), [])
