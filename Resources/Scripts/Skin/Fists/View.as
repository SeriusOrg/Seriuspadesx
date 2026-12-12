/*
 Ztalkah's bare hands, the loot mode's own view.

 This file is part of the XRSpades line of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published
 by the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

namespace spades {
	// The fists hold nothing: the arms are the whole view, and the
	// hands' own places in it are all this skin ever draws. A punch
	// rides the spade's clock (the interface is the spade's), and the
	// hands take turns - a right, then a left, the way two fists work.
	class ViewFistsSkin : BasicViewTool, ISpadeSkin {
		private bool bashing;
		private float actionProgress;

		SpadeActionType ActionType {
			set {
				bashing = value == spades::SpadeActionType::Bash;
			}
		}

		float ActionProgress { set { actionProgress = value; } }

		// The jab is fed through a spring, as the spade feeds its bash:
		// snapped to the impact and let settle back.
		private ViewWeaponSpring punchSpring = ViewWeaponSpring(600, 26);

		private bool wasBashing = false;
		private float lastActionProgress = 0.0F;
		private int punchIndex = 0;

		ViewFistsSkin(Renderer@ r, AudioDevice@ dev) {
			super(r, dev);
		}

		void Update(float dt) {
			float punchTarget = 0.0F;

			if (bashing) {
				// The hit lands as the cooldown restarts: either the
				// action just turned to Bash or the progress wrapped
				// back to a new swing. Snap the spring so the fist is
				// out at once, and let the spring take it home.
				float t = 1.0F - actionProgress;
				punchTarget = SmoothStep(t);
				if (not wasBashing or actionProgress < lastActionProgress) {
					punchIndex++;   // the other fist this time
					punchSpring.position = punchTarget;
					punchSpring.velocity = 0;
				}
			}

			punchSpring.desired = punchTarget;
			wasBashing = bashing;
			lastActionProgress = actionProgress;

			// update base script
			BasicViewTool::Update(dt);

			punchSpring.Update(dt);
		}

		void AddToScene() {
			// View space: x left, y forward, z down - the C++ pairs
			// each hand with its own shoulder on that axis. The hands
			// sit about where a held tool would, one fist per side.
			float sprint = baseSprintSpring.position;
			float putdown = baseRaiseSpring.position;
			float per = sprint + putdown - sprint * putdown;

			// 1 at the impact, back to 0 through the cooldown.
			float punch = punchSpring.position;
			// A right, then a left.
			bool rightPunches = (punchIndex % 2) == 0;

			Vector3 base = GetViewOffset(Vector3(0.1F, 0.6F, 0.32F));
			// Sprint and putdown lower the hands out of the frame.
			base.y -= per * 0.35F;
			base.z += per * 0.4F;
			base.x *= 1.0F - per * 0.5F;

			Vector3 right = base + Vector3(-0.28F, 0.0F, -0.02F);
			Vector3 left = base + Vector3(0.18F, 0.0F, 0.03F);

			if (punch > 0.001F) {
				if (rightPunches) {
					// The right fist goes out and a touch across; the
					// left holds its ground, drawn back a little.
					right.y += punch * 0.5F;
					right.z -= punch * 0.1F;
					right.x += punch * 0.08F;
					left.y -= punch * 0.08F;
					left.z += punch * 0.04F;
				} else {
					left.y += punch * 0.5F;
					left.z -= punch * 0.1F;
					left.x -= punch * 0.08F;
					right.y -= punch * 0.08F;
					right.z += punch * 0.04F;
				}
			}

			// Handedness is the C++'s word to say (the skin rides
			// no IViewToolSkin2): it swaps the hands and mirrors them
			// whole when the weapon side is left.

			leftHand = left;
			rightHand = right;
		}
	}

	// The fists another player sees: their body's own arms swing on
	// the wire's word (ClientPlayer pitches them as the spade's), and
	// no held thing stands in for a bare hand. Nothing is drawn.
	class ThirdPersonFistsSkin : IToolSkin, IThirdPersonToolSkin, ISpadeSkin {
		float SprintState { set {} }
		float RaiseState { set {} }
		Vector3 TeamColor { set {} }
		bool IsMuted { set {} }  // nothing makes a sound here
		Matrix4 OriginMatrix { set {} }
		SpadeActionType ActionType { set {} }
		float ActionProgress { set {} }

		ThirdPersonFistsSkin(Renderer@ r, AudioDevice@ dev) {}

		void Update(float dt) {}

		void AddToScene() {
			// The arms are the weapon; there is nothing to add.
		}
	}

	ISpadeSkin@ CreateViewFistsSkin(Renderer@ r, AudioDevice@ dev) {
		return ViewFistsSkin(r, dev);
	}

	ISpadeSkin@ CreateThirdPersonFistsSkin(Renderer@ r, AudioDevice@ dev) {
		return ThirdPersonFistsSkin(r, dev);
	}
}
