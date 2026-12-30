"""Controller overlap, changing hand and supporting a non-trigger carry."""
import unittest
import test_weapon


class Chain(unittest.TestCase):
    setUp = test_weapon.Weapon.setUp
    tearDown = test_weapon.Weapon.tearDown

    def test_support_while_carrying_and_transfer_back(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            H.left.hand.p={x=72,y=3,z=123}
            P.leftGrip=1;tick(12)
            assert(w.supported and w.contact.side=="l")
            P.rightGrip=0;tick(2)
            assert(w.carry and w.side=="l")
            H.right.hand.p={x=9,y=9,z=123}
            P.rightGrip=1;tick(12)
            assert(w.carry and w.carry.second and w.supported and w.leftTarget and w.rightTarget,log)
            local pin=w.carry.second
            H.right.hand.p.z=136
            tick(6)
            assert(w.carry.second==pin and w.supported)
            local p=w.palm.p
            P.leftGrip=0;tick()
            assert(w.side=="r" and w.held and w.carry and w.contact==pin,log)
            near(w.palm.p.x,p.x);near(w.palm.p.y,p.y);near(w.palm.p.z,p.z)
            tick(5)
            H.left.hand.p={x=w.palm.p.x-204,y=w.palm.p.y-96,z=w.palm.p.z-10}
            P.leftGrip=1;tick(14)
            assert(w.side=="l" and not w.carry and w.supported,log)
            P.rightGrip=0;tick(6)
            assert(w.held and w.side=="l" and not w.supported)
        """)

    def test_overlap_off_grip_comes_into_contact_when_already_squeezed(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            H.left.hand.p={x=84,y=-50,z=128}
            P.leftGrip=1;tick(25)
            assert(not w.supported)
            H.left.hand.p={x=74,y=3,z=124}
            tick(6)
            assert(w.supported and w.contact and w.contact.side=="l",log)
            P.rightGrip=0;tick()
            assert(w.held and w.carry and w.side=="l")
        """)

    def test_held_support_receives_vacated_trigger_both_sides(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            H.left.hand.p={x=70,y=4,z=123}
            P.leftGrip=1;tick(12)
            assert(w.supported and w.contact.side=="l")
            H.left.hand.p={x=31,y=6,z=122}
            P.rightGrip=0;tick(14)
            assert(w.side=="l" and w.held and not w.carry,log)
            H.right.hand.p={x=69,y=8,z=123}
            P.rightGrip=1;tick(10)
            assert(w.supported and w.contact.side=="r")
            H.right.hand.p={x=31,y=8,z=122}
            P.leftGrip=0;tick(14)
            assert(w.side=="r" and w.held and not w.carry,log)
        """)

    def test_new_contact_and_opening_primary_on_same_frame(self):
        self.run_lua(r"""
            model="WP_AKM_C"
            local w=assert(tick(4),log)
            H.left.hand.p={x=70,y=4,z=123}
            P.leftGrip=1;P.rightGrip=0;tick()
            assert(w.held and w.side=="l" and w.carry and w.contact,log)
            P.leftGrip=0;tick(4)
            assert(not w.held)
        """)


if __name__ == "__main__":
    unittest.main()
